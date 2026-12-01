/**
 * =============================================================================
 * ESP32 GitHub Cloud Client
 * โปรแกรมเชื่อมต่อ ESP32 เข้ากับ GitHub REST API เพื่อรับคำสั่งและส่งค่าเซนเซอร์
 * 
 * ไลบรารีที่จำเป็น:
 * 1. ArduinoJson (ค้นหาและติดตั้งผ่าน Arduino IDE Library Manager)
 * 2. ไลบรารีมาตรฐานที่มาพร้อมบอร์ด ESP32: WiFi, HTTPClient, WiFiClientSecure
 * =============================================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <PZEM004T.h>
#include <Preferences.h>
#include <mbedtls/base64.h>
#include <time.h>
#include <esp_task_wdt.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"

#define WDT_TIMEOUT_SEC 30

// ตรวจสอบไฟล์การตั้งค่า
#if __has_include("config.h")
  #include "config.h"
#else
  #include "config.example.h"
#endif

// ขาเชื่อมต่อ PZEM-004T (RX=18 ต่อเข้า TX ของ PZEM, TX=19 ต่อเข้า RX ของ PZEM)
#ifndef PZEM_RX_PIN
  #define PZEM_RX_PIN 18
#endif
#ifndef PZEM_TX_PIN
  #define PZEM_TX_PIN 19
#endif

PZEM004T pzem(SoftSerial, PZEM_RX_PIN, PZEM_TX_PIN);

// ค่าเริ่มต้นสำรองสำหรับเซิร์ฟเวอร์เก็บข้อมูล ESP32-S3 ในวงแลน (ค่าเริ่มต้น false เพื่อให้ส่งขึ้น GitHub อย่างเดียวเมื่ออยู่นอกสถานที่)
#ifndef ENABLE_S3_LOCAL_SERVER
  #define ENABLE_S3_LOCAL_SERVER false
#endif
#ifndef S3_SERVER_URL
  #define S3_SERVER_URL "http://192.168.1.200"
#endif
#ifndef S3_API_KEY
  #define S3_API_KEY "s3iot-e2c5b36126e00bb2"
#endif
#ifndef S3_DEVICE_ID
  #define S3_DEVICE_ID "esp32-relay-x4"
#endif

// ตัวแปรจัดเก็บสถานะ
Preferences relayPrefs;
String currentFileSha = "";
String lastCommandEtag = "";
String cachedDisplayJson = "";
String cachedCommandsJson = "";
unsigned long lastPollTime = 0;
unsigned long lastTelemetryTime = 0;
unsigned long lastPzemTime = 0;
unsigned long s3SeqCounter = 0;
bool isFirstCommandFetch = true;

// ค่าที่อ่านได้ล่าสุดจากเซนเซอร์วัดพลังงานไฟฟ้า PZEM-004T
float pzemVoltage = 0.0f;
float pzemCurrent = 0.0f;
float pzemPower = 0.0f;
float pzemEnergy = 0.0f;
float pzemFrequency = 0.0f;
float pzemPf = 0.0f;
bool pzemValid = false;

// สถานะคำสั่งปัจจุบัน
bool stateRelay1 = false;
bool stateRelay2 = false;
bool stateRelay3 = false;
bool stateRelay4 = false;
bool stateLed = false;
bool stateTestRelays = false;
String stateMode = "manual";
float stateTargetTemp = 25.0;

// เซิร์ฟเวอร์ NTP สำหรับเวลามาตรฐาน
const char* ntpServer1 = "pool.ntp.org";
const char* ntpServer2 = "time.google.com";

// =============================================================================
// Helper Functions: Base64 Encoding & Decoding
// =============================================================================
String base64Decode(const String& input) {
  // กรอง newline characters ที่ GitHub API อาจจะแนบมา
  String cleanInput = "";
  for (unsigned int i = 0; i < input.length(); i++) {
    char c = input.charAt(i);
    if (c != '\r' && c != '\n' && c != ' ') {
      cleanInput += c;
    }
  }

  size_t inputLen = cleanInput.length();
  size_t maxOutputLen = (inputLen * 3) / 4 + 4;
  unsigned char* output = (unsigned char*)malloc(maxOutputLen);
  if (!output) return "";

  size_t outputLen = 0;
  int ret = mbedtls_base64_decode(output, maxOutputLen, &outputLen, 
                                  (const unsigned char*)cleanInput.c_str(), inputLen);
  
  String result = "";
  if (ret == 0) {
    output[outputLen] = '\0';
    result = String((char*)output);
  } else {
    Serial.printf("[Base64] Decode failed with code: %d\n", ret);
  }
  free(output);
  return result;
}

String base64Encode(const String& input) {
  size_t inputLen = input.length();
  size_t maxOutputLen = (inputLen * 4) / 3 + 4;
  unsigned char* output = (unsigned char*)malloc(maxOutputLen);
  if (!output) return "";

  size_t outputLen = 0;
  int ret = mbedtls_base64_encode(output, maxOutputLen, &outputLen, 
                                  (const unsigned char*)input.c_str(), inputLen);
  String result = "";
  if (ret == 0) {
    output[outputLen] = '\0';
    result = String((char*)output);
  }
  free(output);
  return result;
}

// ฟังก์ชันสร้าง Timestamp รูปแบบ ISO 8601 (UTC)
String getIsoTimestamp() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 1000)) {
    return "2026-09-17T00:00:00Z";
  }
  char buf[30];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);
  return String(buf);
}

// =============================================================================
// อ่านค่าจากเซนเซอร์ PZEM-004T (RX=18, TX=19)
// =============================================================================
void initPzemSensor() {
  pzem.setLogOutput(&Serial);
  Serial.println(F("Start testing PZEM-004T on ESP32 (RX=18, TX=19)"));

  uint8_t address = 0;
  if (pzem.readAddress(address)) {
    Serial.print(F("Detected custom address: 0x"));
    Serial.println(address, HEX);
  } else {
    Serial.print(F("Address read failed: "));
    Serial.println(PZEM004T::errorToString(pzem.getLastError()));
  }
}

bool pollPzemMeasurements(bool waitForFrame = false) {
  bool updated = pzem.update();
  if (!updated && waitForFrame) {
    unsigned long startWait = millis();
    while (!updated && (millis() - startWait < 350)) {
      delay(5);
      updated = pzem.update();
    }
  }

  if (updated) {
    const PZEM004T::Measurements data = pzem.getData();
    pzemVoltage   = isnan(data.voltage)   ? 0.0f : data.voltage;
    pzemCurrent   = isnan(data.current)   ? 0.0f : data.current;
    pzemPower     = isnan(data.power)     ? 0.0f : data.power;
    pzemEnergy    = isnan(data.energy)    ? 0.0f : data.energy;
    pzemFrequency = isnan(data.frequency) ? 0.0f : data.frequency;
    pzemPf        = isnan(data.pf)        ? 0.0f : data.pf;
    pzemValid     = true;

    Serial.println(F("\n--- PZEM measurements ---"));
    Serial.print(F("Voltage     : ")); Serial.print(data.voltage, 1);   Serial.println(F(" V"));
    Serial.print(F("Current     : ")); Serial.print(data.current, 3);   Serial.println(F(" A"));
    Serial.print(F("Power       : ")); Serial.print(data.power, 1);     Serial.println(F(" W"));
    Serial.print(F("Energy      : ")); Serial.print(data.energy, 3);    Serial.println(F(" kWh"));
    Serial.print(F("Frequency   : ")); Serial.print(data.frequency, 1); Serial.println(F(" Hz"));
    Serial.print(F("Power factor: ")); Serial.println(data.pf, 2);
    return true;
  } else if (waitForFrame) {
    Serial.print(F("Read failed: "));
    Serial.println(PZEM004T::errorToString(pzem.getLastError()));
  }
  return false;
}

// =============================================================================
// ส่งข้อมูลบันทึกเข้าเซิร์ฟเวอร์โลคอล ESP32-S3 (http://192.168.1.200/api/v1/ingest)
// =============================================================================
bool pushToS3LocalServer(const char* eventType) {
  if (!ENABLE_S3_LOCAL_SERVER) return false;
  if (WiFi.status() != WL_CONNECTED) return false;
  if (strlen(S3_SERVER_URL) == 0) return false;

  s3SeqCounter++;

  #if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument s3Doc;
  #else
    DynamicJsonDocument s3Doc(512);
  #endif

  s3Doc["dev"] = S3_DEVICE_ID;
  s3Doc["seq"] = s3SeqCounter;
  JsonObject data = s3Doc["data"].to<JsonObject>();
  data["event"] = eventType;
  data["voltage"] = serialized(String(pzemVoltage, 1));
  data["current"] = serialized(String(pzemCurrent, 3));
  data["power"] = serialized(String(pzemPower, 1));
  data["energy"] = serialized(String(pzemEnergy, 3));
  data["frequency"] = serialized(String(pzemFrequency, 1));
  data["pf"] = serialized(String(pzemPf, 2));
  data["relay1"] = stateRelay1;
  data["relay2"] = stateRelay2;
  data["relay3"] = stateRelay3;
  data["relay4"] = stateRelay4;
  data["led"] = stateLed;
  data["mode"] = stateMode;
  data["rssi"] = WiFi.RSSI();

  String body;
  serializeJson(s3Doc, body);

  WiFiClient lanClient;
  HTTPClient http;
  String ingestUrl = String(S3_SERVER_URL) + "/api/v1/ingest";

  http.setConnectTimeout(1200);
  http.setTimeout(1500);
  if (!http.begin(lanClient, ingestUrl)) {
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", S3_API_KEY);

  int code = http.POST(body);
  bool ok = (code >= 200 && code < 300);
  if (ok) {
    Serial.printf("[ESP32-S3] บันทึกข้อมูล (%s, seq #%lu) ลง %s สำเร็จ\n", eventType, s3SeqCounter, S3_SERVER_URL);
  } else {
    Serial.printf("[ESP32-S3] ส่งข้อมูลไป %s ไม่สำเร็จ (HTTP %d)\n", S3_SERVER_URL, code);
  }
  http.end();
  return ok;
}

// =============================================================================
// =============================================================================
// จัดการ Hardware GPIO (บอร์ดรีเลย์ 4 ช่อง)
// =============================================================================
// ฟังก์ชันช่วยสั่งงานขาพินรีเลย์ตามระดับสัญญาณ Active Low / High
void writeRelayPin(int pin, bool state) {
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(pin, state ? LOW : HIGH);
  } else {
    digitalWrite(pin, state ? HIGH : LOW);
  }
}

// ตัวแปรเก็บสถานะปัจจุบันที่ขาฮาร์ดแวร์ทำงานอยู่จริง
static bool currentHwR1 = false;
static bool currentHwR2 = false;
static bool currentHwR3 = false;
static bool currentHwR4 = false;

void saveRelaysToNvs() {
  relayPrefs.begin("relay_state", false);
  relayPrefs.putBool("r1", stateRelay1);
  relayPrefs.putBool("r2", stateRelay2);
  relayPrefs.putBool("r3", stateRelay3);
  relayPrefs.putBool("r4", stateRelay4);
  relayPrefs.putString("mode", stateMode);
  relayPrefs.end();
}

void loadRelaysFromNvs() {
  relayPrefs.begin("relay_state", true);
  stateRelay1 = relayPrefs.getBool("r1", false);
  stateRelay2 = relayPrefs.getBool("r2", false);
  stateRelay3 = relayPrefs.getBool("r3", false);
  stateRelay4 = relayPrefs.getBool("r4", false);
  stateMode   = relayPrefs.getString("mode", "manual");
  relayPrefs.end();
}

void setupHardware() {
  // ตั้งค่าดึงขา GPIO 0 (Boot Strapping Pin) เป็น INPUT_PULLUP ป้องกันการลอย (Float) เวลาถอดสายโปรแกรม TX/RX
  pinMode(0, INPUT_PULLUP);

  pinMode(PIN_RELAY_1, OUTPUT);
  pinMode(PIN_RELAY_2, OUTPUT);
  pinMode(PIN_RELAY_3, OUTPUT);
  pinMode(PIN_RELAY_4, OUTPUT);
  pinMode(PIN_LED, OUTPUT);

  // กู้คืนสถานะรีเลย์ล่าสุดจาก NVS Flash (กันไฟดับแล้วสถานะหายก่อนต่อ Wi-Fi ติด)
  loadRelaysFromNvs();
  writeRelayPin(PIN_RELAY_1, stateRelay1);
  currentHwR1 = stateRelay1;
  writeRelayPin(PIN_RELAY_2, stateRelay2);
  currentHwR2 = stateRelay2;
  writeRelayPin(PIN_RELAY_3, stateRelay3);
  currentHwR3 = stateRelay3;
  writeRelayPin(PIN_RELAY_4, stateRelay4);
  currentHwR4 = stateRelay4;
  digitalWrite(PIN_LED, LOW);
}

void applyHardwareOutputs() {
  // ควบคุมรีเลย์แบบ Soft-Start หน่วงเวลาเรียงตัว 80ms (Staggered Activation)
  // เพื่อป้องกันกระแสไฟกระชาก (Inrush Current) ทำให้แรงดันไฟ 5V/3.3V ตกจนบอร์ดรีเซ็ต
  if (stateRelay1 != currentHwR1) {
    writeRelayPin(PIN_RELAY_1, stateRelay1);
    currentHwR1 = stateRelay1;
    if (stateRelay1) delay(80);
  }

  if (stateRelay2 != currentHwR2) {
    writeRelayPin(PIN_RELAY_2, stateRelay2);
    currentHwR2 = stateRelay2;
    if (stateRelay2) delay(80);
  }

  if (stateRelay3 != currentHwR3) {
    writeRelayPin(PIN_RELAY_3, stateRelay3);
    currentHwR3 = stateRelay3;
    if (stateRelay3) delay(80);
  }

  if (stateRelay4 != currentHwR4) {
    writeRelayPin(PIN_RELAY_4, stateRelay4);
    currentHwR4 = stateRelay4;
    if (stateRelay4) delay(80);
  }

  // ไฟ LED บนบอร์ด
  digitalWrite(PIN_LED, stateLed ? HIGH : LOW);
}

// ฟังก์ชันทดสอบการทำงานของรีเลย์ทั้ง 4 ช่อง (Self-Test Sequence แบบ Soft-Start)
void runRelaySelfTest() {
  Serial.println("\n>>> [สเต็ป 1] ทดสอบเปิด-ปิดทีละช่อง (1 -> 4) <<<");
  const int pins[4] = {PIN_RELAY_1, PIN_RELAY_2, PIN_RELAY_3, PIN_RELAY_4};

  for (int i = 0; i < 4; i++) {
    writeRelayPin(pins[i], true);
    Serial.printf("Relay %d (GPIO %d) -> [ เปิด / ON ]\n", i + 1, pins[i]);
    delay(1000);

    writeRelayPin(pins[i], false);
    Serial.printf("Relay %d -> [ ปิด / OFF ]\n", i + 1);
    delay(400);
  }

  Serial.println("\n>>> [สเต็ป 2] ทดสอบเปิดพร้อมกัน 4 ช่อง (เปิดแบบ Soft-Start ทีละตัว 80ms) <<<");
  for (int i = 0; i < 4; i++) {
    writeRelayPin(pins[i], true);
    delay(80); // หน่วง 80ms ป้องกันกระแสไฟกระชาก
  }
  Serial.println("เปิดครบทั้ง 4 ช่องแล้ว (รอ 2 วินาที)...");
  delay(2000);

  Serial.println(">>> สั่งปิดพร้อมกันทั้งหมด 4 ช่อง <<<");
  for (int i = 0; i < 4; i++) {
    writeRelayPin(pins[i], false);
    delay(30);
  }
  Serial.println("ปิดครบทั้ง 4 ช่อง (รอ 1 วินาที)...");
  delay(1000);

  // คืนสถานะปัจจุบันตามคำสั่งเดิม
  currentHwR1 = !stateRelay1; // บังคับให้อัปเดตสถานะเดิม
  currentHwR2 = !stateRelay2;
  currentHwR3 = !stateRelay3;
  currentHwR4 = !stateRelay4;
  applyHardwareOutputs();
  Serial.println("--- สิ้นสุดการทดสอบรีเลย์ กลับสู่คำสั่งปกติเรียบร้อย ---\n");
}

// =============================================================================
// เชื่อมต่อ WiFi & NTP
// =============================================================================
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.printf("[WiFi] กำลังเชื่อมต่อไปยัง SSID: %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);
  WiFi.setSleep(false); // ปิด Modem Sleep เพื่อให้รับส่งข้อมูลเสถียร ไม่หลุดบ่อย
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    delay(250);
    // ไฟ LED กะพริบเร็วขณะกำลังเชื่อมต่อ Wi-Fi (สังเกตได้แม้ไม่ได้ต่อ Serial Monitor)
    digitalWrite(PIN_LED, (attempts % 2 == 0) ? HIGH : LOW);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] เชื่อมต่อสำเร็จ!");
    Serial.printf("[WiFi] IP Address: %s | RSSI: %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());

    // ซิงค์เวลาจาก NTP Server และรอสั้นๆ เพื่อให้ Timestamp แรกถูกต้อง
    configTime(0, 0, ntpServer1, ntpServer2);
    Serial.print("[NTP] กำลังซิงค์เวลามาตรฐาน");
    struct tm timeinfo;
    int ntpTries = 0;
    while (!getLocalTime(&timeinfo, 250) && ntpTries < 16) {
      Serial.print(".");
      ntpTries++;
    }
    if (ntpTries < 16) {
      Serial.println(" สำเร็จ!");
    } else {
      Serial.println(" รอซิงค์ในรอบถัดไป");
    }

    // กระพริบ 3 ครั้งสั้นๆ แสดงว่าเชื่อมต่อ Wi-Fi สำเร็จสมบูรณ์แล้ว
    for (int i = 0; i < 3; i++) {
      digitalWrite(PIN_LED, HIGH);
      delay(70);
      digitalWrite(PIN_LED, LOW);
      delay(70);
    }
  } else {
    Serial.println("\n[WiFi] เชื่อมต่อไม่สำเร็จ จะลองใหม่ในรอบถัดไป");
    digitalWrite(PIN_LED, LOW);
  }
}

// ฟังก์ชันแปลง URL ป้องกันข้อผิดพลาด HTTP 400 กรณีชื่อโฟลเดอร์มีเว้นวรรค
String urlEncodeString(const String& str) {
  String encoded = "";
  for (unsigned int i = 0; i < str.length(); i++) {
    char c = str.charAt(i);
    if (c == ' ') {
      encoded += "%20";
    } else {
      encoded += c;
    }
  }
  return encoded;
}

// =============================================================================
// ดึงคำสั่งจาก GitHub (Fetch Commands)
// =============================================================================
void fetchCommandsFromGitHub() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure(); // ไม่ตรวจ Root CA เพื่อความยืดหยุ่นบนไมโครคอนโทรลเลอร์
  client.setTimeout(10); // จำกัด Timeout 10 วินาที ป้องกันโปรแกรมค้าง

  HTTPClient http;
  String cleanRepo = GITHUB_REPO;
  cleanRepo.trim();
  cleanRepo.replace(" ", "-"); // แปลงเว้นวรรคเป็น - ป้องกันข้อผิดพลาด

  String encodedPath = urlEncodeString(GITHUB_FILE_PATH);
  String url = String("https://api.github.com/repos/") + GITHUB_OWNER + "/" + cleanRepo + 
               "/contents/" + encodedPath + "?ref=" + GITHUB_BRANCH;

  http.begin(client, url);
  const char* headerKeys[] = {"ETag"};
  http.collectHeaders(headerKeys, 1);
  http.addHeader("User-Agent", "ESP32-GitHub-Client");
  http.addHeader("Accept", "application/vnd.github+json");
  if (strlen(GITHUB_TOKEN) > 0 && String(GITHUB_TOKEN) != "ghp_YOUR_PERSONAL_ACCESS_TOKEN_HERE") {
    http.addHeader("Authorization", String("Bearer ") + GITHUB_TOKEN);
  }
  if (lastCommandEtag.length() > 0 && currentFileSha.length() > 0) {
    http.addHeader("If-None-Match", lastCommandEtag);
  }

  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_NOT_MODIFIED) {
    // 304 Not Modified: ไม่มีการเปลี่ยนแปลง ประหยัด RAM และไม่กินโควตา GitHub API (0 quota!)
    http.end();
    return;
  }

  if (httpCode == HTTP_CODE_OK) {
    String newEtag = http.header("ETag");
    if (newEtag.length() > 0) lastCommandEtag = newEtag;
    String payload = http.getString();

    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument apiDoc;
    #else
      DynamicJsonDocument apiDoc(8192);
    #endif

    DeserializationError error = deserializeJson(apiDoc, payload);
    if (!error) {
      currentFileSha = apiDoc["sha"].as<String>();
      String encodedContent = apiDoc["content"].as<String>();

      // ถอดรหัส Base64 ของเนื้อหาไฟล์
      String decodedJson = base64Decode(encodedContent);

      #if ARDUINOJSON_VERSION_MAJOR >= 7
        JsonDocument stateDoc;
      #else
        DynamicJsonDocument stateDoc(4096);
      #endif

      DeserializationError stateError = deserializeJson(stateDoc, decodedJson);
      if (!stateError) {
        bool prevR1 = stateRelay1;
        bool prevR2 = stateRelay2;
        bool prevR3 = stateRelay3;
        bool prevR4 = stateRelay4;
        bool prevLed = stateLed;

        // อ่านคำสั่งจาก JSON
        stateRelay1 = stateDoc["commands"]["relay1"] | false;
        stateRelay2 = stateDoc["commands"]["relay2"] | false;
        stateRelay3 = stateDoc["commands"]["relay3"] | false;
        stateRelay4 = stateDoc["commands"]["relay4"] | false;
        stateLed = stateDoc["commands"]["led"] | false;
        stateTestRelays = stateDoc["commands"]["test_relays"] | false;
        stateMode = stateDoc["commands"]["mode"] | "manual";
        stateTargetTemp = stateDoc["commands"]["target_temp"] | 25.0;

        bool stateChanged = !isFirstCommandFetch && (
          prevR1 != stateRelay1 || prevR2 != stateRelay2 ||
          prevR3 != stateRelay3 || prevR4 != stateRelay4 ||
          prevLed != stateLed || stateTestRelays
        );
        isFirstCommandFetch = false;

        // แคชโครงสร้างคำสั่ง commands ทั้งหมดไว้เพื่อไม่ให้สูญหายหรือถูกเขียนทับตอนส่ง Telemetry
        if (stateDoc["commands"].is<JsonObject>()) {
          cachedCommandsJson = "";
          serializeJson(stateDoc["commands"], cachedCommandsJson);
        }

        // บันทึกข้อมูลสถานะจอภาพ ESP32_LVGL ไว้เพื่อคงค่าไว้เสมอตอนส่ง Telemetry
        if (stateDoc["display"].is<JsonObject>()) {
          cachedDisplayJson = "";
          serializeJson(stateDoc["display"], cachedDisplayJson);
        }

        Serial.println("[GitHub] อัปเดตคำสั่งสำเร็จ:");
        Serial.printf("  > Relay 1: %s (ขา %d)\n", stateRelay1 ? "ON" : "OFF", PIN_RELAY_1);
        Serial.printf("  > Relay 2: %s (ขา %d)\n", stateRelay2 ? "ON" : "OFF", PIN_RELAY_2);
        Serial.printf("  > Relay 3: %s (ขา %d)\n", stateRelay3 ? "ON" : "OFF", PIN_RELAY_3);
        Serial.printf("  > Relay 4: %s (ขา %d)\n", stateRelay4 ? "ON" : "OFF", PIN_RELAY_4);
        Serial.printf("  > LED:     %s (ขา %d)\n", stateLed ? "ON" : "OFF", PIN_LED);
        Serial.printf("  > Mode:    %s | Target: %.1f °C\n", stateMode.c_str(), stateTargetTemp);
        Serial.printf("  > Current SHA: %s\n", currentFileSha.substring(0, 7).c_str());

        // หากมีคำสั่งทดสอบรีเลย์ ให้รันฟังก์ชัน Self-Test
        if (stateTestRelays) {
          pushToS3LocalServer("relay_self_test");
          runRelaySelfTest();
          stateTestRelays = false;
        } else {
          // ส่งออกไปยังขาฮาร์ดแวร์ทันที และบันทึกลง NVS Flash เมื่อมีการเปลี่ยนสถานะ
          applyHardwareOutputs();
          if (stateChanged) {
            saveRelaysToNvs();
            pushToS3LocalServer("relay_state_change");
          }
        }
      } else {
        Serial.printf("[JSON] แปลง State JSON ล้มเหลว: %s\n", stateError.c_str());
      }
    } else {
      Serial.printf("[JSON] แปลง GitHub API Response ล้มเหลว: %s\n", error.c_str());
    }
  } else {
    Serial.printf("[GitHub] ดึงข้อมูลล้มเหลว HTTP Code: %d\n", httpCode);
  }

  http.end();
}

// =============================================================================
// ส่งสถานะเซนเซอร์และข้อมูลบอร์ดขึ้นไปอัปเดตบน GitHub (Push Telemetry)
// =============================================================================
void pushTelemetryToGitHub() {
  // หากตั้งค่าปิดส่งอัตโนมัติ (ENABLE_AUTO_TELEMETRY_PUSH = false) จะไม่สร้าง Commit เพื่อป้องกันอีเมลแจ้งเตือน
  if (!ENABLE_AUTO_TELEMETRY_PUSH) return;
  if (WiFi.status() != WL_CONNECTED) return;
  if (currentFileSha.length() == 0) {
    Serial.println("[GitHub] ยังไม่มี SHA ปัจจุบัน จะดึงข้อมูลก่อนส่งอัปเดต...");
    fetchCommandsFromGitHub();
    if (currentFileSha.length() == 0) return;
  }

  // อ่านค่าล่าสุดจากเซนเซอร์ PZEM-004T ก่อนส่งขึ้น GitHub
  pollPzemMeasurements(true);
  int currentRssi = WiFi.RSSI();
  unsigned long uptimeSec = millis() / 1000;
  String nowIso = getIsoTimestamp();

  #if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument rootDoc;
  #else
    DynamicJsonDocument rootDoc(4096);
  #endif

  // คงสถานะคำสั่งปัจจุบันไว้ (ดึงจากแคชคำสั่งล่าสุดเสมอ เพื่อไม่ให้เขียนทับคำสั่งใหม่ที่ส่งมาจากจอสัมผัสหรือเว็บ)
  bool usedCachedCommands = false;
  if (cachedCommandsJson.length() > 0) {
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument cmdDoc;
    #else
      DynamicJsonDocument cmdDoc(1024);
    #endif
    DeserializationError cmdErr = deserializeJson(cmdDoc, cachedCommandsJson);
    if (!cmdErr) {
      rootDoc["commands"] = cmdDoc;
      rootDoc["commands"]["test_relays"] = false;
      usedCachedCommands = true;
    }
  }

  if (!usedCachedCommands) {
    JsonObject commands = rootDoc["commands"].to<JsonObject>();
    commands["relay1"] = stateRelay1;
    commands["relay2"] = stateRelay2;
    commands["relay3"] = stateRelay3;
    commands["relay4"] = stateRelay4;
    commands["led"] = stateLed;
    commands["test_relays"] = false;
    commands["mode"] = stateMode;
    commands["target_temp"] = stateTargetTemp;
  }

  // ข้อมูล Telemetry ล่าสุดจาก PZEM-004T (Voltage, Current, Power, Energy, Frequency, PF)
  JsonObject telemetry = rootDoc["telemetry"].to<JsonObject>();
  telemetry["voltage"] = serialized(String(pzemVoltage, 1));
  telemetry["current"] = serialized(String(pzemCurrent, 3));
  telemetry["power"] = serialized(String(pzemPower, 1));
  telemetry["energy"] = serialized(String(pzemEnergy, 3));
  telemetry["frequency"] = serialized(String(pzemFrequency, 1));
  telemetry["pf"] = serialized(String(pzemPf, 2));
  telemetry["pzem_valid"] = pzemValid;
  telemetry["rssi"] = currentRssi;
  telemetry["uptime_sec"] = uptimeSec;
  telemetry["last_seen"] = nowIso;
  telemetry["ip_address"] = WiFi.localIP().toString();

  // คงสถานะจอภาพ ESP32_LVGL ไว้เสมอ (ถ้ามี) เพื่อไม่ให้สถานะหน้าจอหาย
  if (cachedDisplayJson.length() > 0) {
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument dispDoc;
    #else
      DynamicJsonDocument dispDoc(1024);
    #endif
    DeserializationError dispErr = deserializeJson(dispDoc, cachedDisplayJson);
    if (!dispErr) {
      rootDoc["display"] = dispDoc;
    }
  }

  // Meta
  JsonObject meta = rootDoc["meta"].to<JsonObject>();
  meta["version"] = "1.1.0";
  meta["updated_by"] = "ESP32_Relay_Device";
  meta["updated_at"] = nowIso;

  // แปลงเป็น JSON String และเข้ารหัส Base64
  String jsonOutput;
  serializeJsonPretty(rootDoc, jsonOutput);
  String encodedOutput = base64Encode(jsonOutput);

  // สร้าง Payload สำหรับ GitHub PUT Request (ระบุบอทและข้อความ [skip ci] [silent] ป้องกันอีเมลเตือน 100%)
  #if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument putDoc;
  #else
    DynamicJsonDocument putDoc(8192);
  #endif

  putDoc["message"] = "ESP32: Update telemetry & heartbeat (" + nowIso + ") [skip ci] [silent] [no-notify]";
  JsonObject committer = putDoc["committer"].to<JsonObject>();
  committer["name"] = "github-actions[bot]";
  committer["email"] = "41898282+github-actions[bot]@users.noreply.github.com";
  JsonObject author = putDoc["author"].to<JsonObject>();
  author["name"] = "github-actions[bot]";
  author["email"] = "41898282+github-actions[bot]@users.noreply.github.com";

  putDoc["content"] = encodedOutput;
  putDoc["sha"] = currentFileSha;
  putDoc["branch"] = GITHUB_BRANCH;

  String putPayload;
  serializeJson(putDoc, putPayload);

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(10); // จำกัด Timeout 10 วินาที ป้องกันค้าง

  HTTPClient http;
  String cleanRepo = GITHUB_REPO;
  cleanRepo.trim();
  cleanRepo.replace(" ", "-");

  String encodedPath = urlEncodeString(GITHUB_FILE_PATH);
  String url = String("https://api.github.com/repos/") + GITHUB_OWNER + "/" + cleanRepo + 
               "/contents/" + encodedPath;

  http.begin(client, url);
  http.addHeader("User-Agent", "ESP32-GitHub-Client");
  http.addHeader("Accept", "application/vnd.github+json");
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + GITHUB_TOKEN);

  Serial.println("\n[GitHub] กำลังส่ง Telemetry & Heartbeat ขึ้น GitHub...");
  int httpCode = http.PUT(putPayload);

  if (httpCode == HTTP_CODE_OK || httpCode == 201) {
    String response = http.getString();
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument resDoc;
    #else
      DynamicJsonDocument resDoc(4096);
    #endif
    deserializeJson(resDoc, response);
    currentFileSha = resDoc["content"]["sha"].as<String>();
    lastCommandEtag = ""; // รีเซ็ต ETag หลังอัปเดต Telemetry สำเร็จ

    Serial.println("[GitHub] ส่ง Telemetry สำเร็จ!");
    Serial.printf("  > New Commit SHA: %s\n", currentFileSha.substring(0, 7).c_str());
    Serial.printf("  > PZEM: %.1fV | %.3fA | %.1fW | %.3fkWh | %.1fHz | PF:%.2f | RSSI: %ddBm | Uptime: %lus\n",
                  pzemVoltage, pzemCurrent, pzemPower, pzemEnergy, pzemFrequency, pzemPf, currentRssi, uptimeSec);
  } else {
    Serial.printf("[GitHub] ส่งข้อมูลไม่สำเร็จ HTTP Code: %d\n", httpCode);
    if (httpCode > 0) {
      Serial.println(http.getString());
    }
    if (httpCode == 409) {
      Serial.println("[GitHub] เกิด Conflict! จะทำการดึงข้อมูล SHA ล่าสุดในรอบถัดไป");
      currentFileSha = ""; // รีเซ็ตเพื่อดึง SHA ใหม่
    }
  }

  http.end();

  // ส่งข้อมูล Telemetry & สถานะรีเลย์เก็บลง ESP32-S3 Data Server ในวงแลนด้วย
  pushToS3LocalServer("telemetry");
}

// =============================================================================
// ระบบ Watchdog Timer ป้องกันระบบค้าง
// =============================================================================
void initWatchdog() {
  #if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    esp_task_wdt_config_t twdt_config = {
      .timeout_ms = WDT_TIMEOUT_SEC * 1000,
      .idle_core_mask = 0,
      .trigger_panic = true
    };
    esp_task_wdt_reconfigure(&twdt_config);
    esp_task_wdt_add(NULL);
  #else
    esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
    esp_task_wdt_add(NULL);
  #endif
}

// =============================================================================
// Arduino Setup & Main Loop
// =============================================================================
void setup() {
  // 1. ปิด Brownout Detector ทันทีเป็นคำสั่งแรกสุด ป้องกันไฟตกช่วงเสียบอะแดปเตอร์ทำให้ชิปรีเซ็ต
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

  // 2. หน่วงเวลาสั้นๆ 150ms เพื่อให้แรงดันไฟจากอะแดปเตอร์เสถียร
  delay(150);

  // 3. เริ่มต้น Serial (ไม่จำเป็นต้องเปิด Serial Monitor บอร์ดก็ทำงานได้ตามปกติ)
  Serial.begin(115200);

  Serial.println("\n==========================================");
  Serial.println("   ESP32 GitHub Cloud Client เริ่มทำงาน    ");
  Serial.println("==========================================");

  // 4. ติดตั้งฮาร์ดแวร์รีเลย์, GPIO 0 Pullup และเซนเซอร์วัดพลังงาน PZEM-004T
  setupHardware();
  initPzemSensor();

  // 5. ติดตั้งระบบ Watchdog Timer ป้องกันค้าง
  initWatchdog();

  // 6. เชื่อมต่อ Wi-Fi
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);
  WiFi.setSleep(false);
  connectWiFi();

  // 7. ดึงคำสั่งครั้งแรกทันทีที่เปิดเครื่อง
  fetchCommandsFromGitHub();

  // 8. ส่งรายงานตัว Heartbeat ครั้งแรกทันทีเพื่อให้หน้าเว็บขึ้นออนไลน์
  if (ENABLE_AUTO_TELEMETRY_PUSH) {
    pushTelemetryToGitHub();
  }
}

void loop() {
  // รีเซ็ต Watchdog Timer เสมอ
  esp_task_wdt_reset();

  // ไฟสถานะชีวจิต Heartbeat LED (กระพริบสั้นๆ แสดงการทำงานเมื่อต่อแค่ไฟเลี้ยง ไม่ได้ต่อจอ Serial Monitor)
  static unsigned long lastHeartbeatLed = 0;
  if (WiFi.status() == WL_CONNECTED) {
    unsigned long now = millis();
    if (now - lastHeartbeatLed >= 2500) {
      lastHeartbeatLed = now;
      if (!stateLed) { // หากไม่ได้สั่งเปิดไฟค้างไว้จากหน้าเว็บ ให้กะพริบจังหวะชีพจร
        digitalWrite(PIN_LED, HIGH);
        delay(25);
        digitalWrite(PIN_LED, LOW);
        delay(60);
        digitalWrite(PIN_LED, HIGH);
        delay(25);
        digitalWrite(PIN_LED, LOW);
      }
    }
  }

  // ตรวจสอบและเชื่อมต่อ WiFi ซ้ำหากหลุด
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastWifiReconnect = 0;
    if (millis() - lastWifiReconnect >= 10000) {
      lastWifiReconnect = millis();
      Serial.println("[WiFi] หลุดการเชื่อมต่อ กำลังเชื่อมต่อใหม่อัตโนมัติ...");
      connectWiFi();
    }
  }

  unsigned long currentMillis = millis();

  // อัปเดตและอ่านค่าจากเซนเซอร์ PZEM-004T พร้อมตัวกรองสัญญาณรบกวน EMI (Outlier/Glitch Filter)
  if (pzem.update()) {
    const PZEM004T::Measurements data = pzem.getData();
    float v   = isnan(data.voltage)   ? 0.0f : data.voltage;
    float a   = isnan(data.current)   ? 0.0f : data.current;
    float w   = isnan(data.power)     ? 0.0f : data.power;
    float kwh = isnan(data.energy)    ? 0.0f : data.energy;
    float hz  = isnan(data.frequency) ? 0.0f : data.frequency;
    float pf  = isnan(data.pf)        ? 0.0f : data.pf;

    // ตรวจสอบขอบเขตทางกายภาพของ PZEM-004T-100A (ป้องกันค่าพุ่งผิดปกติจาก EMI ตอนสับโหลดหนัก)
    bool vOk   = (v >= 0.0f && v <= 300.0f) && (v == 0.0f || v >= 60.0f);
    bool aOk   = (a >= 0.0f && a <= 100.0f);
    bool wOk   = (w >= 0.0f && w <= 25000.0f) && (v == 0.0f || a < 0.1f || w <= (v * a + 80.0f));
    bool kwhOk = (kwh >= 0.0f && kwh <= 99999.0f) && (!pzemValid || fabsf(kwh - pzemEnergy) <= 10.0f);
    bool hzOk  = (hz == 0.0f || (hz >= 45.0f && hz <= 65.0f));
    bool pfOk  = (pf >= 0.0f && pf <= 1.05f);

    if (vOk && aOk && wOk && kwhOk && hzOk && pfOk) {
      pzemVoltage   = v;
      pzemCurrent   = a;
      pzemPower     = w;
      pzemEnergy    = kwh;
      pzemFrequency = hz;
      pzemPf        = pf;
      pzemValid     = true;

      if (currentMillis - lastPzemTime >= 2000) {
        lastPzemTime = currentMillis;
        Serial.println(F("\n--- PZEM measurements ---"));
        Serial.print(F("Voltage     : ")); Serial.print(pzemVoltage, 1);   Serial.println(F(" V"));
        Serial.print(F("Current     : ")); Serial.print(pzemCurrent, 3);   Serial.println(F(" A"));
        Serial.print(F("Power       : ")); Serial.print(pzemPower, 1);     Serial.println(F(" W"));
        Serial.print(F("Energy      : ")); Serial.print(pzemEnergy, 3);    Serial.println(F(" kWh"));
        Serial.print(F("Frequency   : ")); Serial.print(pzemFrequency, 1); Serial.println(F(" Hz"));
        Serial.print(F("Power factor: ")); Serial.println(pzemPf, 2);
      }
    } else {
      Serial.printf("[PZEM] ⚠️ กรองทิ้งเฟรม EMI ผิดปกติ: V=%.1f A=%.3f W=%.1f kWh=%.3f Hz=%.1f PF=%.2f\n",
                    v, a, w, kwh, hz, pf);
    }
  } else if (currentMillis - lastPzemTime >= 2000) {
    lastPzemTime = currentMillis;
    if (!pzem.isBusy()) {
      Serial.print(F("Read failed: "));
      Serial.println(PZEM004T::errorToString(pzem.getLastError()));
    }
  }

  // รอบดึงคำสั่ง (Polling Commands)
  if (currentMillis - lastPollTime >= POLL_COMMANDS_INTERVAL_MS) {
    lastPollTime = currentMillis;
    fetchCommandsFromGitHub();
  }

  // รอบส่งสถานะเซนเซอร์ (Push Telemetry - ทำงานเฉพาะเมื่อเปิด ENABLE_AUTO_TELEMETRY_PUSH)
  if (ENABLE_AUTO_TELEMETRY_PUSH && (currentMillis - lastTelemetryTime >= PUSH_TELEMETRY_INTERVAL_MS)) {
    lastTelemetryTime = currentMillis;
    pushTelemetryToGitHub();
  }

  delay(50);
}
