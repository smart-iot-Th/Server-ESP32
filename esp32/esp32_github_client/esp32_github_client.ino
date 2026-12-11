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
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <PZEM004T.h>
#include <Preferences.h>
#include <mbedtls/base64.h>
#include <time.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "portal_ui.h"

#define WDT_TIMEOUT_SEC 45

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
Preferences netPrefs;
WebServer portalServer(80);
DNSServer dnsServer;

enum DeviceNetMode {
  NET_MODE_CONFIG = 0,
  NET_MODE_ONLINE = 1,
  NET_MODE_OFFLINE = 2
};

DeviceNetMode activeNetMode = NET_MODE_CONFIG;
String savedWifiSsid = "";
String savedWifiPass = "";
bool bootCountCleared = false;
unsigned long pendingSwitchToOnlineAt = 0;

// สถานะทดสอบเชื่อมต่อ Wi-Fi แบบไม่บล็อกใน Config Mode (0=idle, 1=connecting, 2=connected, 3=failed)
uint8_t cfgConnectState = 0;
unsigned long cfgConnectStartMs = 0;
unsigned long cfgConnectTriggerAt = 0;
String cfgTargetSsid = "";
String cfgTargetPass = "";

String currentFileSha = "";
String lastCommandEtag = "";
String cachedDisplayJson = "";
String cachedCommandsJson = "";
unsigned long lastPollTime = 0;
unsigned long lastTelemetryTime = 0;
unsigned long lastS3PushTime = 0;
unsigned long lastPzemTime = 0;
unsigned long lastPzemValidMs = 0;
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

// ฟังก์ชันสร้าง Timestamp รูปแบบ ISO 8601 (UTC) — คืนค่าว่างหาก NTP ยังไม่ซิงค์ (ห้ามคืนวันที่เก่าหลอกระบบออฟไลน์)
String getIsoTimestamp() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 500)) {
    return "";
  }
  if (timeinfo.tm_year + 1900 < 2024) {
    return "";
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

// ตัวกรองสัญญาณรบกวน EMI กลางสำหรับ PZEM-004T-100A (ใช้ร่วมกันทั้งใน loop และก่อนส่งขึ้น GitHub)
bool ingestPzemData(const PZEM004T::Measurements& data, bool printLog) {
  float v   = isnan(data.voltage)   ? 0.0f : data.voltage;
  float a   = isnan(data.current)   ? 0.0f : data.current;
  float w   = isnan(data.power)     ? 0.0f : data.power;
  float kwh = isnan(data.energy)    ? 0.0f : data.energy;
  float hz  = isnan(data.frequency) ? 0.0f : data.frequency;
  float pf  = isnan(data.pf)        ? 0.0f : data.pf;

  bool vOk   = (v >= 0.0f && v <= 300.0f) && (v == 0.0f || v >= 60.0f);
  bool aOk   = (a >= 0.0f && a <= 20.0f);
  bool wOk   = (w >= 0.0f && w <= 4800.0f) && (v == 0.0f || a < 0.05f || w <= (v * a * 1.05f + 30.0f));
  bool kwhOk = (kwh >= 0.0f && kwh <= 99999.0f) && (!pzemValid || fabsf(kwh - pzemEnergy) <= 10.0f);
  bool hzOk  = (hz == 0.0f || (hz >= 45.0f && hz <= 65.0f));
  bool pfOk  = (pf >= 0.0f && pf <= 1.05f) && !(w > 200.0f && pf < 0.05f);

  if (vOk && aOk && wOk && kwhOk && hzOk && pfOk) {
    pzemVoltage   = v;
    pzemCurrent   = a;
    pzemPower     = w;
    pzemEnergy    = kwh;
    pzemFrequency = hz;
    pzemPf        = pf;
    pzemValid     = true;
    lastPzemValidMs = millis();

    if (printLog) {
      Serial.println(F("\n--- PZEM measurements ---"));
      Serial.print(F("Voltage     : ")); Serial.print(pzemVoltage, 1);   Serial.println(F(" V"));
      Serial.print(F("Current     : ")); Serial.print(pzemCurrent, 3);   Serial.println(F(" A"));
      Serial.print(F("Power       : ")); Serial.print(pzemPower, 1);     Serial.println(F(" W"));
      Serial.print(F("Energy      : ")); Serial.print(pzemEnergy, 3);    Serial.println(F(" kWh"));
      Serial.print(F("Frequency   : ")); Serial.print(pzemFrequency, 1); Serial.println(F(" Hz"));
      Serial.print(F("Power factor: ")); Serial.println(pzemPf, 2);
    }
    return true;
  } else {
    Serial.printf("[PZEM] ⚠️ กรองทิ้งเฟรม EMI ผิดปกติ: V=%.1f A=%.3f W=%.1f kWh=%.3f Hz=%.1f PF=%.2f\n",
                  v, a, w, kwh, hz, pf);
    return false;
  }
}

bool pollPzemMeasurements(bool waitForFrame = false) {
  bool updated = pzem.update();
  if (!updated && waitForFrame) {
    unsigned long startWait = millis();
    while (!updated && (millis() - startWait < 350)) {
      esp_task_wdt_reset();
      delay(5);
      updated = pzem.update();
    }
  }

  if (updated) {
    return ingestPzemData(pzem.getData(), true);
  } else if (waitForFrame) {
    PZEM004T::Error err = pzem.getLastError();
    if (err != PZEM004T::Error::NONE) {
      Serial.print(F("Read failed: "));
      Serial.println(PZEM004T::errorToString(err));
    }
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
  time_t nowEpoch = time(nullptr);
  if (nowEpoch > 1704067200) {
    s3Doc["ts"] = (long)nowEpoch;
  }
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
void syncNtpTime() {
  configTime(0, 0, ntpServer1, ntpServer2);
  Serial.print("[NTP] กำลังซิงค์เวลามาตรฐาน");
  struct tm timeinfo;
  int ntpTries = 0;
  while (!getLocalTime(&timeinfo, 250) && ntpTries < 16) {
    esp_task_wdt_reset();
    Serial.print(".");
    ntpTries++;
  }
  if (ntpTries < 16) {
    Serial.println(" สำเร็จ!");
  } else {
    Serial.println(" รอซิงค์ในรอบถัดไป");
  }
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  const char* targetSsid = (savedWifiSsid.length() > 0) ? savedWifiSsid.c_str() : WIFI_SSID;
  const char* targetPass = (savedWifiSsid.length() > 0) ? savedWifiPass.c_str() : WIFI_PASSWORD;

  Serial.printf("[WiFi] กำลังเชื่อมต่อไปยัง SSID: %s ", targetSsid);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  WiFi.setSleep(false); // ปิด Modem Sleep เพื่อให้รับส่งข้อมูลเสถียร ไม่หลุดบ่อย
  WiFi.begin(targetSsid, targetPass);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    esp_task_wdt_reset();
    delay(250);
    // ไฟ LED กะพริบเร็วขณะกำลังเชื่อมต่อ Wi-Fi (สังเกตได้แม้ไม่ได้ต่อ Serial Monitor)
    digitalWrite(PIN_LED, (attempts % 2 == 0) ? HIGH : LOW);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] เชื่อมต่อสำเร็จ!");
    Serial.printf("[WiFi] IP Address: %s | RSSI: %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());

    syncNtpTime();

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
  client.setTimeout(8); // จำกัด Timeout 8 วินาที ป้องกัน WDT รีบูตบนสัญญาณ Wi-Fi อ่อน
  client.setHandshakeTimeout(6);

  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(8000);
  http.setReuse(false);

  String cleanRepo = GITHUB_REPO;
  cleanRepo.trim();
  cleanRepo.replace(" ", "-"); // แปลงเว้นวรรคเป็น - ป้องกันข้อผิดพลาด

  String encodedPath = urlEncodeString(GITHUB_FILE_PATH);
  String url = String("https://api.github.com/repos/") + GITHUB_OWNER + "/" + cleanRepo + 
               "/contents/" + encodedPath + "?ref=" + GITHUB_BRANCH;

  int httpCode = -1;
  for (int attempt = 0; attempt < 2; attempt++) {
    esp_task_wdt_reset();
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

    httpCode = http.GET();
    if (httpCode >= 0) break;
    http.end();
    client.stop();
    if (attempt == 0) {
      delay(400);
    }
  }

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
  if (nowIso.length() == 0) {
    esp_task_wdt_reset();
    configTime(0, 0, ntpServer1, ntpServer2);
    delay(200);
    nowIso = getIsoTimestamp();
  }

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
  if (nowIso.length() > 0) {
    telemetry["last_seen"] = nowIso;
  }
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
  if (nowIso.length() > 0) {
    meta["updated_at"] = nowIso;
  }

  // แปลงเป็น JSON String และเข้ารหัส Base64 แล้วคืนหน่วยความจำทันทีก่อนเปิด TLS (ลดปัญหา HTTP -1)
  String encodedOutput;
  {
    String jsonOutput;
    serializeJsonPretty(rootDoc, jsonOutput);
    rootDoc.clear();
    encodedOutput = base64Encode(jsonOutput);
    jsonOutput = "";
  }

  auto buildPutPayload = [&](const String& shaVal) -> String {
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument putDoc;
    #else
      DynamicJsonDocument putDoc(8192);
    #endif
    String tsLabel = nowIso.length() > 0 ? nowIso : ("uptime-" + String(uptimeSec) + "s");
    putDoc["message"] = "ESP32: Update telemetry & heartbeat (" + tsLabel + ") [skip ci] [silent] [no-notify]";
    JsonObject committer = putDoc["committer"].to<JsonObject>();
    committer["name"] = "github-actions[bot]";
    committer["email"] = "41898282+github-actions[bot]@users.noreply.github.com";
    JsonObject author = putDoc["author"].to<JsonObject>();
    author["name"] = "github-actions[bot]";
    author["email"] = "41898282+github-actions[bot]@users.noreply.github.com";
    putDoc["content"] = encodedOutput;
    putDoc["sha"] = shaVal;
    putDoc["branch"] = GITHUB_BRANCH;
    String out;
    serializeJson(putDoc, out);
    return out;
  };

  String cleanRepo = GITHUB_REPO;
  cleanRepo.trim();
  cleanRepo.replace(" ", "-");

  String encodedPath = urlEncodeString(GITHUB_FILE_PATH);
  String url = String("https://api.github.com/repos/") + GITHUB_OWNER + "/" + cleanRepo + 
               "/contents/" + encodedPath;

  auto sendPutOnce = [&](const String& payloadToSend, String& respBody) -> int {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(8); // จำกัด Timeout 8 วินาที ป้องกัน WDT รีบูตบนสัญญาณ Wi-Fi อ่อน
    client.setHandshakeTimeout(6);

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(8000);
    http.setReuse(false);

    int code = -1;
    for (int attempt = 0; attempt < 2; attempt++) {
      esp_task_wdt_reset();
      http.begin(client, url);
      http.addHeader("User-Agent", "ESP32-GitHub-Client");
      http.addHeader("Accept", "application/vnd.github+json");
      http.addHeader("Content-Type", "application/json");
      http.addHeader("Authorization", String("Bearer ") + GITHUB_TOKEN);

      code = http.PUT(payloadToSend);
      if (code >= 0) {
        respBody = http.getString();
        http.end();
        break;
      }
      http.end();
      client.stop();
      if (attempt == 0) {
        Serial.println("[GitHub] TLS ชั่วคราวไม่ตอบสนอง กำลังลองส่งซ้ำอัตโนมัติ...");
        delay(400);
      }
    }
    return code;
  };

  Serial.println("\n[GitHub] กำลังส่ง Telemetry & Heartbeat ขึ้น GitHub...");
  String response = "";
  int httpCode = sendPutOnce(buildPutPayload(currentFileSha), response);

  // หากเกิด 409 Conflict ให้ดึง SHA ล่าสุดแล้วส่งซ้ำทันที 1 ครั้ง (ไม่รอข้ามรอบ 45 วินาที)
  if (httpCode == 409) {
    Serial.println("[GitHub] เกิด 409 Conflict! กำลังดึง SHA ล่าสุดและลองส่งซ้ำทันที...");
    esp_task_wdt_reset();
    currentFileSha = "";
    lastCommandEtag = "";
    fetchCommandsFromGitHub();
    if (currentFileSha.length() > 0) {
      response = "";
      httpCode = sendPutOnce(buildPutPayload(currentFileSha), response);
    }
  }

  if (httpCode == HTTP_CODE_OK || httpCode == 201) {
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument resDoc;
    #else
      DynamicJsonDocument resDoc(4096);
    #endif
    deserializeJson(resDoc, response);
    String nextSha = resDoc["content"]["sha"].as<String>();
    if (nextSha.length() > 0) currentFileSha = nextSha;
    lastCommandEtag = ""; // รีเซ็ต ETag หลังอัปเดต Telemetry สำเร็จ

    Serial.println("[GitHub] ส่ง Telemetry สำเร็จ!");
    Serial.printf("  > New Commit SHA: %s\n", currentFileSha.substring(0, 7).c_str());
    Serial.printf("  > PZEM: %.1fV | %.3fA | %.1fW | %.3fkWh | %.1fHz | PF:%.2f | RSSI: %ddBm | Uptime: %lus\n",
                  pzemVoltage, pzemCurrent, pzemPower, pzemEnergy, pzemFrequency, pzemPf, currentRssi, uptimeSec);
  } else {
    Serial.printf("[GitHub] ส่งข้อมูลไม่สำเร็จ HTTP Code: %d (จะลองใหม่ใน 12 วินาที)\n", httpCode);
    if (httpCode > 0 && response.length() > 0) {
      Serial.println(response);
    }
    if (httpCode == 409) {
      currentFileSha = ""; // รีเซ็ตเพื่อดึง SHA ใหม่
    }
    // ตั้งเวลารอลองใหม่สั้นลงเป็น 12 วินาที แทนการรอเต็ม 45 วินาที
    if (PUSH_TELEMETRY_INTERVAL_MS > 12000) {
      lastTelemetryTime = millis() - (PUSH_TELEMETRY_INTERVAL_MS - 12000);
    }
  }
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
// ระบบ Config Mode (AP + Captive Portal), Offline Mode และ Dual Reset (D2 LED)
// =============================================================================
void blinkD2ResetConfirm() {
  Serial.println("[Reset] ยืนยันการรีเซ็ตด้วยไฟ D2 (กะพริบรัว 10 ครั้ง + ติดค้าง 1 วิ)");
  for (int i = 0; i < 10; i++) {
    esp_task_wdt_reset();
    digitalWrite(PIN_LED, HIGH);
    delay(65);
    digitalWrite(PIN_LED, LOW);
    delay(65);
  }
  digitalWrite(PIN_LED, HIGH);
  delay(1000);
  esp_task_wdt_reset();
  digitalWrite(PIN_LED, LOW);
}

void clearNetConfigToPortal() {
  netPrefs.begin("net_cfg", false);
  netPrefs.putString("mode", "config");
  netPrefs.putString("ssid", "");
  netPrefs.putString("pass", "");
  netPrefs.putInt("boot_cnt", 0);
  netPrefs.end();
}

void triggerFactoryConfigReset() {
  clearNetConfigToPortal();
  blinkD2ResetConfirm();
  Serial.println("[Reset] รีสตาร์ทเข้าสู่ Config Mode...");
  delay(150);
  ESP.restart();
}

void handleCaptiveRedirect() {
  portalServer.sendHeader("Location", "http://192.168.4.1/", true);
  portalServer.send(302, "text/plain", "");
}

void handleAppleCaptiveCheck() {
  if (activeNetMode == NET_MODE_CONFIG && cfgConnectState == 2) {
    portalServer.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
    return;
  }
  handleCaptiveRedirect();
}

void handleAndroidCaptiveCheck() {
  if (activeNetMode == NET_MODE_CONFIG && cfgConnectState == 2) {
    portalServer.send(204, "text/plain", "");
    return;
  }
  handleCaptiveRedirect();
}

void startConfigPortalMode() {
  activeNetMode = NET_MODE_CONFIG;
  pendingSwitchToOnlineAt = 0;
  cfgConnectState = 0;
  cfgConnectTriggerAt = 0;

  WiFi.disconnect(true, true);
  delay(100);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  WiFi.softAP("SmartPower-Setup");
  IPAddress apIp = WiFi.softAPIP();
  dnsServer.start(53, "*", apIp);

  portalServer.stop();
  portalServer.on("/", HTTP_GET, []() {
    portalServer.send_P(200, "text/html", PORTAL_CONFIG_HTML);
  });
  portalServer.on("/generate_204", HTTP_GET, handleAndroidCaptiveCheck);
  portalServer.on("/gen_204", HTTP_GET, handleAndroidCaptiveCheck);
  portalServer.on("/hotspot-detect.html", HTTP_GET, handleAppleCaptiveCheck);
  portalServer.on("/library/test/success.html", HTTP_GET, handleAppleCaptiveCheck);
  portalServer.on("/fwlink", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/ncsi.txt", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/connecttest.txt", HTTP_GET, handleCaptiveRedirect);
  portalServer.onNotFound([]() {
    portalServer.send_P(200, "text/html", PORTAL_CONFIG_HTML);
  });

  // สแกน Wi-Fi พร้อมตัดชื่อซ้ำและเรียงจาก RSSI แรง/เสถียรสุดไปอ่อนสุด
  portalServer.on("/api/scan", HTTP_GET, []() {
    esp_task_wdt_reset();
    int n = WiFi.scanNetworks(false, false);
    struct NetItem { String ssid; int32_t rssi; bool open; };
    std::vector<NetItem> items;

    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      if (s.length() == 0) continue;
      int32_t r = WiFi.RSSI(i);
      bool isOpen = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
      bool found = false;
      for (auto &it : items) {
        if (it.ssid == s) {
          if (r > it.rssi) { it.rssi = r; it.open = isOpen; }
          found = true;
          break;
        }
      }
      if (!found) items.push_back({s, r, isOpen});
    }
    WiFi.scanDelete();

    std::sort(items.begin(), items.end(), [](const NetItem& a, const NetItem& b) {
      return a.rssi > b.rssi;
    });

    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument doc;
    #else
      DynamicJsonDocument doc(2048);
    #endif
    JsonArray arr = doc.to<JsonArray>();
    int limit = items.size() > 15 ? 15 : items.size();
    for (int i = 0; i < limit; i++) {
      JsonObject obj = arr.add<JsonObject>();
      obj["ssid"] = items[i].ssid;
      obj["rssi"] = items[i].rssi;
      obj["open"] = items[i].open;
    }
    String out;
    serializeJson(arr, out);
    portalServer.send(200, "application/json", out);
  });

  // เริ่มคำสั่งทดสอบเชื่อมต่อแบบไม่บล็อก (ตอบกลับ HTTP ทันทีก่อนสลับ Channel ป้องกันมือถือหลุดกลางคัน)
  portalServer.on("/api/connect", HTTP_POST, []() {
    if (!portalServer.hasArg("plain")) {
      portalServer.send(400, "application/json", "{\"started\":false,\"error\":\"Missing JSON\"}");
      return;
    }
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument doc;
    #else
      DynamicJsonDocument doc(512);
    #endif
    if (deserializeJson(doc, portalServer.arg("plain"))) {
      portalServer.send(400, "application/json", "{\"started\":false,\"error\":\"Invalid JSON\"}");
      return;
    }
    String ssid = doc["ssid"] | "";
    String pass = doc["password"] | "";
    ssid.trim();
    if (ssid.length() == 0) {
      portalServer.send(400, "application/json", "{\"started\":false,\"error\":\"กรุณาระบุชื่อ Wi-Fi\"}");
      return;
    }

    cfgTargetSsid = ssid;
    cfgTargetPass = pass;
    cfgConnectState = 1;
    cfgConnectTriggerAt = millis() + 220; // รอส่ง HTTP Response ออกไปให้เสร็จก่อนเรียก WiFi.begin()
    cfgConnectStartMs = millis();
    portalServer.send(200, "application/json", "{\"started\":true}");
  });

  portalServer.on("/api/connect-status", HTTP_GET, []() {
    if (cfgConnectState == 2) {
      String ipStr = WiFi.localIP().toString();
      portalServer.send(200, "application/json", "{\"state\":\"connected\",\"ip\":\"" + ipStr + "\"}");
    } else if (cfgConnectState == 3) {
      portalServer.send(200, "application/json", "{\"state\":\"failed\"}");
    } else if (cfgConnectState == 1) {
      portalServer.send(200, "application/json", "{\"state\":\"connecting\"}");
    } else {
      portalServer.send(200, "application/json", "{\"state\":\"idle\"}");
    }
  });

  // เลือกโหมด Offline
  portalServer.on("/api/set-offline", HTTP_POST, []() {
    netPrefs.begin("net_cfg", false);
    netPrefs.putString("mode", "offline");
    netPrefs.putInt("boot_cnt", 0);
    netPrefs.end();
    portalServer.send(200, "application/json", "{\"ok\":true}");
    Serial.println("[Config] บันทึกโหมด Offline กำลังรีบูต...");
    delay(600);
    ESP.restart();
  });

  portalServer.begin();
  Serial.printf("[Config Mode] เปิด AP: SmartPower-Setup | http://%s\n", apIp.toString().c_str());
}

void startOfflinePortalMode() {
  activeNetMode = NET_MODE_OFFLINE;
  WiFi.disconnect(true, true);
  delay(100);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  WiFi.softAP("SmartPower-Offline");
  IPAddress apIp = WiFi.softAPIP();
  dnsServer.start(53, "*", apIp);

  portalServer.stop();
  portalServer.on("/", HTTP_GET, []() {
    portalServer.send_P(200, "text/html", PORTAL_OFFLINE_HTML);
  });
  portalServer.on("/generate_204", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/gen_204", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/hotspot-detect.html", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/library/test/success.html", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/fwlink", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/ncsi.txt", HTTP_GET, handleCaptiveRedirect);
  portalServer.on("/connecttest.txt", HTTP_GET, handleCaptiveRedirect);
  portalServer.onNotFound([]() {
    portalServer.send_P(200, "text/html", PORTAL_OFFLINE_HTML);
  });

  portalServer.on("/api/live", HTTP_GET, []() {
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument doc;
    #else
      DynamicJsonDocument doc(384);
    #endif
    doc["v"] = serialized(String(pzemVoltage, 1));
    doc["a"] = serialized(String(pzemCurrent, 3));
    doc["w"] = serialized(String(pzemPower, 1));
    doc["e"] = serialized(String(pzemEnergy, 3));
    doc["f"] = serialized(String(pzemFrequency, 1));
    doc["pf"] = serialized(String(pzemPf, 2));
    doc["valid"] = pzemValid;
    doc["r1"] = stateRelay1;
    doc["r2"] = stateRelay2;
    doc["r3"] = stateRelay3;
    doc["r4"] = stateRelay4;
    doc["uptime"] = millis() / 1000;
    String out;
    serializeJson(doc, out);
    portalServer.send(200, "application/json", out);
  });

  portalServer.on("/api/relay", HTTP_POST, []() {
    if (!portalServer.hasArg("plain")) {
      portalServer.send(400, "application/json", "{\"ok\":false}");
      return;
    }
    #if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument doc;
    #else
      DynamicJsonDocument doc(256);
    #endif
    if (deserializeJson(doc, portalServer.arg("plain"))) {
      portalServer.send(400, "application/json", "{\"ok\":false}");
      return;
    }
    if (!doc["all"].isNull()) {
      bool st = doc["all"].as<bool>();
      stateRelay1 = st; stateRelay2 = st; stateRelay3 = st; stateRelay4 = st;
    } else {
      int ch = doc["ch"] | 0;
      bool st = doc["state"] | false;
      if (ch == 1) stateRelay1 = st;
      else if (ch == 2) stateRelay2 = st;
      else if (ch == 3) stateRelay3 = st;
      else if (ch == 4) stateRelay4 = st;
    }
    esp_task_wdt_reset();
    applyHardwareOutputs();
    saveRelaysToNvs();
    portalServer.send(200, "application/json", "{\"ok\":true}");
  });

  portalServer.on("/api/reset-mode", HTTP_POST, []() {
    portalServer.send(200, "application/json", "{\"ok\":true}");
    delay(300);
    triggerFactoryConfigReset();
  });

  portalServer.begin();
  Serial.printf("[Offline Mode] เปิด AP: SmartPower-Offline | http://%s\n", apIp.toString().c_str());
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
  Serial.println("   ESP32 Smart Power IoT (Multi-Mode)     ");
  Serial.println("==========================================");

  // 4. ติดตั้งฮาร์ดแวร์รีเลย์, GPIO 0 Pullup และเซนเซอร์วัดพลังงาน PZEM-004T
  setupHardware();
  initPzemSensor();

  // 5. ติดตั้งระบบ Watchdog Timer ป้องกันค้าง
  initWatchdog();

  // 6. ตรวจสอบการกดปุ่ม EN ย้ำ 3 ครั้ง (นับเฉพาะ Hardware Reset / Power-On เท่านั้น ป้องกันรีเซ็ตเองตอนซอฟต์แวร์รีบูต)
  esp_reset_reason_t rstReason = esp_reset_reason();
  bool isHardwareReset = (rstReason == ESP_RST_POWERON || rstReason == ESP_RST_EXT);

  netPrefs.begin("net_cfg", false);
  int bootCnt = netPrefs.getInt("boot_cnt", 0);
  if (isHardwareReset) {
    bootCnt += 1;
    netPrefs.putInt("boot_cnt", bootCnt);
  } else {
    bootCnt = 0;
    netPrefs.putInt("boot_cnt", 0);
    bootCountCleared = true;
  }
  String savedMode = netPrefs.getString("mode", "config");
  savedWifiSsid = netPrefs.getString("ssid", "");
  savedWifiPass = netPrefs.getString("pass", "");
  netPrefs.end();

  if (bootCnt == 2) {
    // กระพริบไฟ D2 สั้น 2 ครั้ง ให้รู้ว่ากด EN ครั้งที่ 2 แล้ว (กดอีกครั้งเดียวจะรีเซ็ต)
    for (int i = 0; i < 2; i++) {
      digitalWrite(PIN_LED, HIGH); delay(90);
      digitalWrite(PIN_LED, LOW);  delay(90);
    }
  } else if (bootCnt >= 3) {
    Serial.println("[Reset] ตรวจพบการกด EN ย้ำ 3 ครั้ง -> รีเซ็ตกลับ Config Mode!");
    clearNetConfigToPortal();
    blinkD2ResetConfirm();
    bootCountCleared = true;
    savedMode = "config";
  }

  // 7. เปิดทำงานตามโหมดที่เลือกไว้
  if (savedMode == "online") {
    activeNetMode = NET_MODE_ONLINE;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);
    WiFi.setSleep(false);
    connectWiFi();
    fetchCommandsFromGitHub();
    if (ENABLE_AUTO_TELEMETRY_PUSH) {
      pushTelemetryToGitHub();
    }
  } else if (savedMode == "offline") {
    startOfflinePortalMode();
  } else {
    startConfigPortalMode();
  }
}

void loop() {
  // รีเซ็ต Watchdog Timer เสมอ
  esp_task_wdt_reset();

  unsigned long currentMillis = millis();

  // เคลียร์ตัวนับ EN Triple-Reset หลังจากบอร์ดทำงานนิ่งเกิน 4.5 วินาที
  if (!bootCountCleared && currentMillis >= 4500) {
    netPrefs.begin("net_cfg", false);
    netPrefs.putInt("boot_cnt", 0);
    netPrefs.end();
    bootCountCleared = true;
  }

  // ตรวจจับการกดปุ่ม BOOT (GPIO 0) ค้างไว้ 5 วินาที เพื่อรีเซ็ตกลับ Config Mode พร้อมไฟ D2 แสดงผล
  static unsigned long bootHoldStart = 0;
  static unsigned long lastResetBlink = 0;
  if (digitalRead(0) == LOW) {
    if (bootHoldStart == 0) {
      bootHoldStart = currentMillis;
      Serial.println("[Reset] กดปุ่ม BOOT ค้าง... กดต่อให้ครบ 5 วินาทีเพื่อรีเซ็ตกลับ Config Mode");
    }
    if (currentMillis - lastResetBlink >= 120) {
      lastResetBlink = currentMillis;
      digitalWrite(PIN_LED, !digitalRead(PIN_LED));
    }
    if (currentMillis - bootHoldStart >= 5000) {
      triggerFactoryConfigReset();
    }
    delay(20);
    return;
  } else {
    if (bootHoldStart != 0) {
      bootHoldStart = 0;
      digitalWrite(PIN_LED, LOW);
    }
  }

  // จัดการการทดสอบเชื่อมต่อ Wi-Fi แบบไม่บล็อกในโหมด Config
  if (activeNetMode == NET_MODE_CONFIG && cfgConnectState == 1) {
    if (cfgConnectTriggerAt > 0 && currentMillis >= cfgConnectTriggerAt) {
      cfgConnectTriggerAt = 0;
      Serial.printf("[Config] เริ่มทดสอบเชื่อมต่อ Wi-Fi: %s\n", cfgTargetSsid.c_str());
      WiFi.begin(cfgTargetSsid.c_str(), cfgTargetPass.c_str());
    }
    if (cfgConnectTriggerAt == 0) {
      if (WiFi.status() == WL_CONNECTED) {
        cfgConnectState = 2;
        savedWifiSsid = cfgTargetSsid;
        savedWifiPass = cfgTargetPass;
        netPrefs.begin("net_cfg", false);
        netPrefs.putString("mode", "online");
        netPrefs.putString("ssid", savedWifiSsid);
        netPrefs.putString("pass", savedWifiPass);
        netPrefs.putInt("boot_cnt", 0);
        netPrefs.end();
        pendingSwitchToOnlineAt = currentMillis + 4200;
        Serial.printf("[Config] เชื่อมต่อสำเร็จ (%s) เตรียมพับหน้า Config อัตโนมัติ...\n", WiFi.localIP().toString().c_str());
      } else if (currentMillis - cfgConnectStartMs >= 11500) {
        cfgConnectState = 3;
        WiFi.disconnect(false);
        Serial.println("[Config] ทดสอบเชื่อมต่อไม่สำเร็จ (Timeout)");
      }
    }
  }

  // ถ้า Config Mode ต่อ Wi-Fi สำเร็จแล้ว ให้ปิด AP และเข้าสู่โหมด Online ปกติ
  if (activeNetMode == NET_MODE_CONFIG && pendingSwitchToOnlineAt > 0 && currentMillis >= pendingSwitchToOnlineAt) {
    pendingSwitchToOnlineAt = 0;
    Serial.println("[Config] ปิดหน้า Config และเข้าสู่โหมด Online เต็มรูปแบบ...");
    portalServer.stop();
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    activeNetMode = NET_MODE_ONLINE;
    syncNtpTime();
    fetchCommandsFromGitHub();
    if (ENABLE_AUTO_TELEMETRY_PUSH) {
      pushTelemetryToGitHub();
    }
  }

  // จัดการ Web Portal ในโหมด Config หรือ Offline
  if (activeNetMode == NET_MODE_CONFIG || activeNetMode == NET_MODE_OFFLINE) {
    dnsServer.processNextRequest();
    portalServer.handleClient();

    // ไฟ D2 แสดงสถานะโหมด Config (กะพริบ 0.5 วิ) หรือ Offline (กะพริบสั้นทุก 2 วิ)
    static unsigned long lastPortalLed = 0;
    if (activeNetMode == NET_MODE_CONFIG) {
      if (currentMillis - lastPortalLed >= 500) {
        lastPortalLed = currentMillis;
        digitalWrite(PIN_LED, !digitalRead(PIN_LED));
      }
    } else {
      if (currentMillis - lastPortalLed >= 2000) {
        lastPortalLed = currentMillis;
        digitalWrite(PIN_LED, HIGH);
        delay(35);
        digitalWrite(PIN_LED, LOW);
      }
    }
  }

  // อัปเดตและอ่านค่าจากเซนเซอร์ PZEM-004T พร้อมตัวกรองสัญญาณรบกวน EMI กลาง
  if (activeNetMode != NET_MODE_CONFIG && pzem.update()) {
    bool shouldPrint = (currentMillis - lastPzemTime >= 2000);
    if (ingestPzemData(pzem.getData(), shouldPrint) && shouldPrint) {
      lastPzemTime = currentMillis;
    }
  } else if (activeNetMode != NET_MODE_CONFIG && (currentMillis - lastPzemTime >= 2000)) {
    lastPzemTime = currentMillis;
    if (!pzem.isBusy()) {
      PZEM004T::Error err = pzem.getLastError();
      if (err != PZEM004T::Error::NONE) {
        Serial.print(F("Read failed: "));
        Serial.println(PZEM004T::errorToString(err));
        // หากเซนเซอร์ Timeout ต่อเนื่องเกิน 12 วินาที (ไฟ AC ดับหลังเคยอ่านค่าได้) ให้เคลียร์ค่าเป็น 0.0V ทันทีเพื่อแจ้งเตือนไฟดับ
        if (pzemValid && (currentMillis - lastPzemValidMs >= 12000)) {
          pzemVoltage   = 0.0f;
          pzemCurrent   = 0.0f;
          pzemPower     = 0.0f;
          pzemFrequency = 0.0f;
          pzemPf        = 0.0f;
          pzemValid     = false;
          Serial.println(F("[PZEM] ⚠️ ไม่ได้รับไฟ AC เกิน 12 วินาที -> รีเซ็ตสถานะเป็น 0.0V (Power Outage)"));
        }
      }
    }
  }

  // งานเฉพาะโหมด Online (GitHub Cloud + Heartbeat + Reconnect)
  if (activeNetMode == NET_MODE_ONLINE) {
    static unsigned long lastHeartbeatLed = 0;
    if (WiFi.status() == WL_CONNECTED) {
      if (currentMillis - lastHeartbeatLed >= 2500) {
        lastHeartbeatLed = currentMillis;
        if (!stateLed) {
          digitalWrite(PIN_LED, HIGH);
          delay(25);
          digitalWrite(PIN_LED, LOW);
          delay(60);
          digitalWrite(PIN_LED, HIGH);
          delay(25);
          digitalWrite(PIN_LED, LOW);
        }
      }
    } else {
      static unsigned long lastWifiReconnect = 0;
      if (currentMillis - lastWifiReconnect >= 10000) {
        lastWifiReconnect = currentMillis;
        Serial.println("[WiFi] หลุดการเชื่อมต่อ กำลังเชื่อมต่อใหม่อัตโนมัติ...");
        connectWiFi();
      }
    }

    if (currentMillis - lastPollTime >= POLL_COMMANDS_INTERVAL_MS) {
      lastPollTime = currentMillis;
      fetchCommandsFromGitHub();
    }

    if (ENABLE_AUTO_TELEMETRY_PUSH && (currentMillis - lastTelemetryTime >= PUSH_TELEMETRY_INTERVAL_MS)) {
      lastTelemetryTime = currentMillis;
      pushTelemetryToGitHub();
    }

    // ส่งข้อมูล Telemetry เข้า ESP32-S3 ในวงแลนแบบอิสระจาก GitHub (ทำงานได้แม้เน็ต/GitHub หลุดชั่วคราว)
    if (ENABLE_S3_LOCAL_SERVER && WiFi.status() == WL_CONNECTED && (currentMillis - lastS3PushTime >= PUSH_TELEMETRY_INTERVAL_MS)) {
      lastS3PushTime = currentMillis;
      pushToS3LocalServer("telemetry");
    }
  }

  delay(20);
}
