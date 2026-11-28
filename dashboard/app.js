/**
 * ESP32 GitHub Cloud Hub - Application Logic
 * Manages state synchronization with GitHub REST API
 */

(function () {
  'use strict';

  // State
  const STORAGE_KEY = 'esp32_github_config_v1';
  const S3_SEQ_KEY = 'esp32_s3_seq_v1';

  // ค่าเริ่มต้นของ ESP32-S3 Local Data Server
  const SERVER = "http://192.168.1.200";
  const API_KEY = "s3iot-e2c5b36126e00bb2";

  const DEFAULT_CONFIG = {
    owner: 'smart-iot-Th',
    repo: 'Server-ESP32',
    branch: 'main',
    path: 'data/state.json',
    token: '',
    interval: 3000,
    s3Enabled: true,
    s3Url: SERVER,
    s3Key: API_KEY,
    s3AutoLog: true
  };

  let config = { ...DEFAULT_CONFIG };

  let currentState = null;
  let currentSha = null;
  let pollIntervalId = null;
  let s3PollIntervalId = null;
  let isCommitting = false;

  // ESP32-S3 Server State & Caches
  let s3Online = false;
  let s3TimeSyncedOnce = false;
  let s3RecentCache = [];
  let s3MonthlyCache = [];
  let lastBridgedTelemetrySeen = null;

  // Cooldown Protection Locks ป้องกันสถานะสวิตช์เด้งกลับ (Hold Guard 3.5 วินาที)
  const optimisticLocks = {
    relay1: 0,
    relay2: 0,
    relay3: 0,
    relay4: 0,
    led: 0
  };
  const OPTIMISTIC_HOLD_MS = 3500;

  // DOM Elements
  const el = {
    statusBadge: document.getElementById('device-status-badge'),
    statusText: document.getElementById('device-status-text'),
    displayStatusBadge: document.getElementById('display-status-badge'),
    displayStatusText: document.getElementById('display-status-text'),
    s3StatusBadge: document.getElementById('s3-status-badge'),
    s3StatusText: document.getElementById('s3-status-text'),
    navTabDashboard: document.getElementById('nav-tab-dashboard'),
    navTabHistory: document.getElementById('nav-tab-history'),
    navHistoryBadge: document.getElementById('nav-history-badge'),
    viewDashboard: document.getElementById('view-dashboard'),
    viewHistory: document.getElementById('view-history'),
    btnRefresh: document.getElementById('btn-refresh'),
    btnOpenSettings: document.getElementById('btn-open-settings'),
    noticeBar: document.getElementById('notice-bar'),
    noticeText: document.getElementById('notice-text'),
    syncIndicator: document.getElementById('sync-indicator'),

    // Glance Bar
    glanceActiveRelays: document.getElementById('glance-active-relays'),
    glanceWifiRssi: document.getElementById('glance-wifi-rssi'),
    glanceTemp: document.getElementById('glance-temp'),

    // Relay Cards (Interactive Tiles)
    relayCard1: document.getElementById('relay-card-1'),
    relayCard2: document.getElementById('relay-card-2'),
    relayCard3: document.getElementById('relay-card-3'),
    relayCard4: document.getElementById('relay-card-4'),

    // Controls
    cmdRelay1: document.getElementById('cmd-relay1'),
    relay1Label: document.getElementById('relay1-state-label'),
    cmdRelay2: document.getElementById('cmd-relay2'),
    relay2Label: document.getElementById('relay2-state-label'),
    cmdRelay3: document.getElementById('cmd-relay3'),
    relay3Label: document.getElementById('relay3-state-label'),
    cmdRelay4: document.getElementById('cmd-relay4'),
    relay4Label: document.getElementById('relay4-state-label'),
    btnTestAllRelays: document.getElementById('btn-test-all-relays'),
    btnTurnAllOn: document.getElementById('btn-turn-all-on'),
    btnTurnAllOff: document.getElementById('btn-turn-all-off'),
    cmdLed: document.getElementById('cmd-led'),
    ledLabel: document.getElementById('led-state-label'),
    btnModeAuto: document.getElementById('btn-mode-auto'),
    btnModeManual: document.getElementById('btn-mode-manual'),
    cmdServerStandby: document.getElementById('cmd-server-standby'),
    standbyStateLabel: document.getElementById('standby-state-label'),
    cmdTargetTemp: document.getElementById('cmd-target-temp'),
    targetTempVal: document.getElementById('target-temp-val'),
    chkSilentMode: document.getElementById('chk-silent-mode'),
    silentModeLabel: document.getElementById('silent-mode-label'),

    // Telemetry (PZEM-004T & Hardware)
    teleVoltage: document.getElementById('tele-voltage'),
    voltageBar: document.getElementById('voltage-bar'),
    teleCurrent: document.getElementById('tele-current'),
    currentBar: document.getElementById('current-bar'),
    telePower: document.getElementById('tele-power'),
    powerBar: document.getElementById('power-bar'),
    teleEnergy: document.getElementById('tele-energy'),
    teleFrequency: document.getElementById('tele-frequency'),
    telePf: document.getElementById('tele-pf'),
    pfBar: document.getElementById('pf-bar'),
    teleRssi: document.getElementById('tele-rssi'),
    teleRssiQuality: document.getElementById('tele-rssi-quality'),
    teleUptime: document.getElementById('tele-uptime'),
    teleIp: document.getElementById('tele-ip'),
    teleLastSeen: document.getElementById('tele-last-seen'),
    teleSha: document.getElementById('tele-sha'),
    teleUpdatedBy: document.getElementById('tele-updated-by'),

    // Dual Device Status Matrix
    pillRelayBoard: document.getElementById('pill-relay-board'),
    deviceRelaySub: document.getElementById('device-relay-sub'),
    teleIpDetail: document.getElementById('tele-ip-detail'),
    teleRelayRssiVal: document.getElementById('tele-relay-rssi-val'),
    teleRelayUptimeVal: document.getElementById('tele-relay-uptime-val'),

    pillDisplayBoard: document.getElementById('pill-display-board'),
    deviceDisplaySub: document.getElementById('device-display-sub'),
    teleDispIp: document.getElementById('tele-disp-ip'),
    teleDispRssi: document.getElementById('tele-disp-rssi'),
    teleDispAction: document.getElementById('tele-disp-action'),

    // ESP32-S3 Status Card & Analytics Section
    pillS3Server: document.getElementById('pill-s3-server'),
    deviceS3Sub: document.getElementById('device-s3-sub'),
    teleS3Ip: document.getElementById('tele-s3-ip'),
    teleS3Rssi: document.getElementById('tele-s3-rssi'),
    teleS3Flash: document.getElementById('tele-s3-flash'),
    teleS3Written: document.getElementById('tele-s3-written'),

    s3SubtitleUrl: document.getElementById('s3-subtitle-url'),
    btnS3SaveNow: document.getElementById('btn-s3-save-now'),
    btnS3Refresh: document.getElementById('btn-s3-refresh'),
    linkS3Console: document.getElementById('link-s3-console'),
    s3StatNet: document.getElementById('s3-stat-net'),
    s3StatFlash: document.getElementById('s3-stat-flash'),
    s3StatMem: document.getElementById('s3-stat-mem'),
    s3StatPipe: document.getElementById('s3-stat-pipe'),

    tabBtnS3Recent: document.getElementById('tab-btn-s3-recent'),
    tabBtnS3Monthly: document.getElementById('tab-btn-s3-monthly'),
    s3PanelRecent: document.getElementById('s3-panel-recent'),
    s3PanelMonthly: document.getElementById('s3-panel-monthly'),
    chkS3AutoLog: document.getElementById('chk-s3-auto-log'),

    s3RecentDevFilter: document.getElementById('s3-recent-dev-filter'),
    s3RecentSort: document.getElementById('s3-recent-sort'),
    s3RecentLimit: document.getElementById('s3-recent-limit'),
    s3RecentCount: document.getElementById('s3-recent-count'),
    s3RecentTbody: document.getElementById('s3-recent-tbody'),

    s3MonthlyFileSelect: document.getElementById('s3-monthly-file-select'),
    s3MonthlyFilename: document.getElementById('s3-monthly-filename'),
    s3MonthlyDevFilter: document.getElementById('s3-monthly-dev-filter'),
    btnS3LoadMonthly: document.getElementById('btn-s3-load-monthly'),
    btnS3ExportCsv: document.getElementById('btn-s3-export-csv'),
    s3KpiCount: document.getElementById('s3-kpi-count'),
    s3KpiTemp: document.getElementById('s3-kpi-temp'),
    s3KpiHum: document.getElementById('s3-kpi-hum'),
    s3KpiDevs: document.getElementById('s3-kpi-devs'),
    s3ChartEmpty: document.getElementById('s3-chart-empty'),
    s3TrendSvg: document.getElementById('s3-trend-svg'),
    s3MonthlyTbody: document.getElementById('s3-monthly-tbody'),

    // ESP32 Status Verification Banner
    espBanner: document.getElementById('esp-status-banner'),
    espIcon: document.getElementById('esp-status-icon'),
    espTitle: document.getElementById('esp-status-title'),
    espDesc: document.getElementById('esp-status-desc'),
    btnVerifyEsp: document.getElementById('btn-verify-esp'),

    // Activity Log
    logConsole: document.getElementById('log-console'),
    btnClearLog: document.getElementById('btn-clear-log'),

    // Settings Modal
    modal: document.getElementById('settings-modal'),
    btnCloseModal: document.getElementById('btn-close-modal'),
    cfgOwner: document.getElementById('cfg-owner'),
    cfgRepo: document.getElementById('cfg-repo'),
    cfgBranch: document.getElementById('cfg-branch'),
    cfgPath: document.getElementById('cfg-path'),
    cfgToken: document.getElementById('cfg-token'),
    btnToggleToken: document.getElementById('btn-toggle-token'),
    cfgInterval: document.getElementById('cfg-interval'),
    cfgS3Enabled: document.getElementById('cfg-s3-enabled'),
    cfgS3Url: document.getElementById('cfg-s3-url'),
    cfgS3Key: document.getElementById('cfg-s3-key'),
    btnToggleS3Key: document.getElementById('btn-toggle-s3-key'),
    btnTestS3: document.getElementById('btn-test-s3'),
    btnTestConn: document.getElementById('btn-test-connection'),
    btnSaveSettings: document.getElementById('btn-save-settings')
  };

  // =========================================================================
  // Initialization
  // =========================================================================
  function init() {
    loadConfig();
    initDefaultMonthlyFilename();
    bindEvents();

    if (config.owner && config.repo) {
      if (config.token && el.noticeBar) el.noticeBar.style.display = 'none';
      log(`กำลังเชื่อมต่อ GitHub API (${config.owner}/${config.repo})...`, 'system');
      fetchState();
      setupPolling();
    } else {
      tryLocalFallback();
    }

    // เริ่มต้นเชื่อมต่อ ESP32-S3 Data Server ในเครือข่ายภายใน
    initS3Integration();
  }

  function initDefaultMonthlyFilename() {
    if (!el.s3MonthlyFilename) return;
    const now = new Date();
    const ym = `${now.getFullYear()}-${String(now.getMonth() + 1).padStart(2, '0')}.ndjson`;
    el.s3MonthlyFilename.value = ym;
  }

  function loadConfig() {
    const saved = localStorage.getItem(STORAGE_KEY);
    if (saved) {
      try {
        const parsed = JSON.parse(saved);
        config = { ...DEFAULT_CONFIG, ...parsed };
      } catch (e) {
        console.error('Failed to parse saved config', e);
      }
    }

    // Auto-fix: แก้ไขและลบชื่อโฟลเดอร์เครื่อง "Server ESP32/" ที่อาจปนเปื้อนมา
    if (config.path) {
      config.path = config.path.replace(/^Server[\s_-]*ESP32\/?/i, '').trim();
      if (!config.path || config.path.includes('Server ESP32')) {
        config.path = 'data/state.json';
      }
    } else {
      config.path = 'data/state.json';
    }

    // Auto-fix: ชื่อ repo ต้องเป็น Server-ESP32
    if (!config.repo || config.repo === 'Server ESP32' || config.repo.includes('Server ESP32')) {
      config.repo = 'Server-ESP32';
    }

    // Auto-fix: owner ต้องเป็น smart-iot-Th
    if (!config.owner || config.owner === '67125530108-lang') {
      config.owner = 'smart-iot-Th';
    }

    // Auto-fix: ปรับความถี่ดึงข้อมูลเป็น 3 วินาที เพื่อให้หน้าเว็บรับการกดจากหน้าจอได้ไวขึ้น
    if (!config.interval || config.interval === 5000 || config.interval === '5000') {
      config.interval = '3000';
    }

    // ตั้งค่าเริ่มต้นสำหรับ ESP32-S3 Data Server
    if (config.s3Enabled === undefined) config.s3Enabled = true;
    config.s3Url = (config.s3Url || SERVER).trim().replace(/\/+$/, '');
    config.s3Key = (config.s3Key || API_KEY).trim();
    if (config.s3AutoLog === undefined) config.s3AutoLog = true;

    // บันทึกค่าที่ถูกแก้ไขถูกต้องกลับลง localStorage ทันที
    localStorage.setItem(STORAGE_KEY, JSON.stringify(config));

    // Fill modal fields with detected/saved values or defaults
    el.cfgOwner.value = config.owner;
    el.cfgRepo.value = config.repo;
    el.cfgBranch.value = config.branch || 'main';
    el.cfgPath.value = config.path;
    el.cfgToken.value = config.token || '';
    el.cfgInterval.value = config.interval !== undefined ? String(config.interval) : '3000';

    if (el.cfgS3Enabled) el.cfgS3Enabled.checked = !!config.s3Enabled;
    if (el.cfgS3Url) el.cfgS3Url.value = config.s3Url;
    if (el.cfgS3Key) el.cfgS3Key.value = config.s3Key;
    if (el.chkS3AutoLog) el.chkS3AutoLog.checked = !!config.s3AutoLog;
    updateS3LinksUI();
  }

  function updateS3LinksUI() {
    const cleanUrl = getS3ServerUrl();
    if (el.s3SubtitleUrl) el.s3SubtitleUrl.textContent = cleanUrl;
    if (el.teleS3Ip) el.teleS3Ip.textContent = cleanUrl;
    if (el.linkS3Console) el.linkS3Console.href = cleanUrl;
  }

  function saveConfig() {
    config.owner = el.cfgOwner.value.trim() || DEFAULT_CONFIG.owner;
    let repoVal = el.cfgRepo.value.trim() || DEFAULT_CONFIG.repo;
    if (repoVal === 'Server ESP32' || repoVal.includes('Server ESP32')) repoVal = 'Server-ESP32';
    config.repo = repoVal;
    config.branch = el.cfgBranch.value.trim() || 'main';

    let pathVal = el.cfgPath.value.trim() || 'data/state.json';
    pathVal = pathVal.replace(/^Server[\s_-]*ESP32\/?/i, '').trim();
    if (!pathVal || pathVal.includes('Server ESP32')) pathVal = 'data/state.json';
    config.path = pathVal;

    config.token = el.cfgToken.value.trim();
    config.interval = parseInt(el.cfgInterval.value, 10);
    if (Number.isNaN(config.interval)) config.interval = 3000;

    if (el.cfgS3Enabled) config.s3Enabled = el.cfgS3Enabled.checked;
    if (el.cfgS3Url) config.s3Url = (el.cfgS3Url.value.trim() || SERVER).replace(/\/+$/, '');
    if (el.cfgS3Key) config.s3Key = el.cfgS3Key.value.trim() || API_KEY;

    localStorage.setItem(STORAGE_KEY, JSON.stringify(config));
    updateS3LinksUI();
    log('บันทึกการตั้งค่า GitHub และ ESP32-S3 Server สำเร็จ', 'success');

    el.modal.classList.remove('active');
    if (config.token && el.noticeBar) el.noticeBar.style.display = 'none';

    setupPolling();
    fetchState();
    initS3Integration();
  }

  // =========================================================================
  // GitHub API Communications
  // =========================================================================
  function getApiHeaders() {
    const headers = {
      'Accept': 'application/vnd.github+json',
      'X-GitHub-Api-Version': '2022-11-28'
    };
    if (config.token) {
      headers['Authorization'] = `Bearer ${config.token}`;
    }
    return headers;
  }

  async function fetchState() {
    if (!config.owner || !config.repo) {
      return;
    }

    el.btnRefresh.classList.add('spinning');
    el.syncIndicator.textContent = 'กำลังดึงข้อมูล...';

    const url = `https://api.github.com/repos/${config.owner}/${config.repo}/contents/${config.path}?ref=${config.branch}&_t=${Date.now()}`;

    try {
      const res = await fetch(url, {
        headers: getApiHeaders()
      });

      if (!res.ok) {
        if (res.status === 401 || res.status === 403) {
          throw new Error(`การยืนยันตัวตนล้มเหลว (${res.status}) กรุณาตรวจสอบสิทธิ์ GitHub Token ในหน้าต่างตั้งค่า`);
        } else if (res.status === 404) {
          // หากพาธผิด ให้แก้ไขเป็น data/state.json ให้อัตโนมัติทันที
          if (config.path !== 'data/state.json' || config.repo !== 'Server-ESP32') {
            log(`ตรวจพบพาธไฟล์ ${config.path} ไม่ถูกต้อง กำลังปรับเป็น data/state.json ให้อัตโนมัติ...`, 'warn');
            config.path = 'data/state.json';
            config.repo = 'Server-ESP32';
            localStorage.setItem(STORAGE_KEY, JSON.stringify(config));
            if (el.cfgPath) el.cfgPath.value = 'data/state.json';
            if (el.cfgRepo) el.cfgRepo.value = 'Server-ESP32';
            return await fetchState();
          }
          throw new Error(`ไม่พบไฟล์ ${config.path} บน Repository ${config.owner}/${config.repo}`);
        } else {
          throw new Error(`GitHub API ตอบกลับสถานะ ${res.status}: ${res.statusText}`);
        }
      }

      const data = await res.json();
      currentSha = data.sha;

      // Decode base64 content
      const decodedStr = decodeBase64Utf8(data.content);
      const parsed = JSON.parse(decodedStr);

      // ตรวจสอบว่ามีคำสั่งจากจอสัมผัส ESP32_LVGL เข้ามาใหม่หรือไม่
      if (parsed.meta && parsed.meta.updated_by === 'display_touch') {
        const isNewTouch = !currentState || !currentState.meta || currentState.meta.updated_at !== parsed.meta.updated_at;
        if (isNewTouch) {
          log(`🖥️ ได้รับคำสั่งจากจอสัมผัส ESP32 LVGL: ${formatRelaySummary(parsed.commands)}`, 'info');
        }
      }

      currentState = parsed;
      updateUIWithState(currentState);
      maybeBridgeTelemetryToS3(parsed);
      el.syncIndicator.textContent = `ซิงค์แล้ว (${new Date().toLocaleTimeString('th-TH')})`;
      log(`ดึงข้อมูลสำเร็จ (SHA: ${currentSha.substring(0, 7)})`, 'system');

    } catch (err) {
      console.error(err);
      el.syncIndicator.textContent = 'เกิดข้อผิดพลาดในการดึงข้อมูล';
      log(`เกิดข้อผิดพลาด: ${err.message}`, 'error');
    } finally {
      el.btnRefresh.classList.remove('spinning');
    }
  }

  let autoCommitTimer = null;
  function scheduleAutoCommit(customCommands = null) {
    if (el.syncIndicator) {
      el.syncIndicator.textContent = '⚡ กำลังส่งคำสั่ง...';
      el.syncIndicator.style.color = '#38bdf8';
    }
    clearTimeout(autoCommitTimer);
    autoCommitTimer = setTimeout(async () => {
      await commitCommands(customCommands);
    }, 120);
  }

  async function commitCommands(customCommands = null) {
    if (!config.owner || !config.repo || !config.token) {
      openModal();
      log('กรุณาตั้งค่า GitHub Token ก่อนทำการสั่งงาน', 'warn');
      return;
    }

    if (isCommitting) {
      // หากกำลังส่งอยู่ ให้ส่งคำสั่งล่าสุดตามไปอีกรอบ
      clearTimeout(autoCommitTimer);
      autoCommitTimer = setTimeout(() => commitCommands(customCommands), 300);
      return;
    }
    isCommitting = true;

    if (el.syncIndicator) {
      el.syncIndicator.textContent = '⚡ กำลังส่งคำสั่งเรียลไทม์...';
      el.syncIndicator.style.color = '#38bdf8';
    }

    try {
      // 1. Ensure we have the latest SHA
      if (!currentSha) {
        await fetchState();
      }

      // 2. Prepare payload
      const isStandby = el.cmdServerStandby ? el.cmdServerStandby.checked : false;
      const mode = isStandby ? 'standby' : (el.btnModeAuto.classList.contains('active') ? 'auto' : 'manual');
      const commands = customCommands || {
        relay1: isStandby ? false : el.cmdRelay1.checked,
        relay2: isStandby ? false : el.cmdRelay2.checked,
        relay3: isStandby ? false : (el.cmdRelay3 ? el.cmdRelay3.checked : false),
        relay4: isStandby ? false : (el.cmdRelay4 ? el.cmdRelay4.checked : false),
        led: isStandby ? false : el.cmdLed.checked,
        test_relays: false,
        mode: mode,
        target_temp: parseFloat(el.cmdTargetTemp.value)
      };

      const nowIso = new Date().toISOString();
      const updatedState = {
        ...(currentState || {}),
        commands: commands,
        telemetry: (currentState && currentState.telemetry) ? currentState.telemetry : {
          voltage: 0,
          current: 0,
          power: 0,
          energy: 0,
          frequency: 0,
          pf: 0,
          rssi: 0,
          uptime_sec: 0,
          last_seen: nowIso,
          ip_address: "unknown"
        },
        meta: {
          version: "1.0.0",
          updated_by: "web_dashboard",
          updated_at: nowIso
        }
      };

      // บันทึกและรักษาข้อมูล display ของจอสัมผัสไว้เสมอ ไม่ให้ถูก Dashboard เขียนทับ
      if (currentState && currentState.display) {
        updatedState.display = currentState.display;
      }

      const jsonStr = JSON.stringify(updatedState, null, 2);
      const encodedContent = encodeBase64Utf8(jsonStr);
      const commitUrl = `https://api.github.com/repos/${config.owner}/${config.repo}/contents/${config.path}`;
      const commitMsg = isStandby
        ? 'Dashboard: Put server to Standby (Power & Quota Saving)'
        : (commands.test_relays
          ? 'Dashboard: Run Relay Self-Test Sequence (1-4)'
          : `Dashboard: Quick Toggle (R1:${commands.relay1 ? 'ON' : 'OFF'}, R2:${commands.relay2 ? 'ON' : 'OFF'}, R3:${commands.relay3 ? 'ON' : 'OFF'}, R4:${commands.relay4 ? 'ON' : 'OFF'}, LED:${commands.led ? 'ON' : 'OFF'})`);

      const isSilent = el.chkSilentMode ? el.chkSilentMode.checked : true;
      const finalCommitMsg = commitMsg + (isSilent ? ' [skip ci] [silent] [no-notify]' : '');

      const payload = {
        message: finalCommitMsg,
        content: encodedContent,
        sha: currentSha,
        branch: config.branch
      };

      if (isSilent) {
        payload.committer = {
          name: "github-actions[bot]",
          email: "41898282+github-actions[bot]@users.noreply.github.com"
        };
        payload.author = {
          name: "github-actions[bot]",
          email: "41898282+github-actions[bot]@users.noreply.github.com"
        };
      }

      const res = await fetch(commitUrl, {
        method: 'PUT',
        headers: getApiHeaders(),
        body: JSON.stringify(payload)
      });

      if (!res.ok) {
        if (res.status === 409) {
          throw new Error('เกิดสถานะ Conflict (SHA ไม่อัปเดต) กำลังดึงข้อมูลล่าสุด...');
        }
        const errData = await res.json();
        throw new Error(errData.message || `HTTP ${res.status}`);
      }

      const resData = await res.json();
      currentSha = resData.content.sha;
      currentState = updatedState;

      const timeStr = new Date().toLocaleTimeString('th-TH');
      log(`สั่งการสำเร็จ: ${commitMsg} (SHA: ${currentSha.substring(0, 7)})`, 'success');
      if (el.syncIndicator) {
        el.syncIndicator.textContent = `🟢 คำสั่งทำงานแล้ว (${timeStr})`;
        el.syncIndicator.style.color = '#34d399';
      }

      // ส่งบันทึกคำสั่งจาก Web App เข้าเก็บที่ ESP32-S3 Server อัตโนมัติ
      if (config.s3Enabled && config.s3AutoLog) {
        autoLogWebCommandToS3(commands, isStandby);
      }

      if (isStandby) {
        if (pollIntervalId) {
          clearInterval(pollIntervalId);
          pollIntervalId = null;
        }
        el.syncIndicator.textContent = '⏸️ เซิร์ฟเวอร์พักการทำงาน (Standby)';
        el.statusBadge.className = 'status-badge standby';
        el.statusText.textContent = 'พักระบบ (Standby)';
      } else {
        setupPolling();
      }

    } catch (err) {
      console.error(err);
      log(`ล้มเหลวในการส่งคำสั่ง: ${err.message}`, 'error');
      if (el.syncIndicator) {
        el.syncIndicator.textContent = '❌ ส่งคำสั่งไม่สำเร็จ';
        el.syncIndicator.style.color = '#f87171';
      }
      // Retry fetching state to re-sync SHA
      await fetchState();
    } finally {
      isCommitting = false;
    }
  }

  // =========================================================================
  // Local Demo Fallback (If accessed locally before config)
  // =========================================================================
  async function tryLocalFallback() {
    try {
      let res = await fetch('data/state.json').catch(() => null);
      if (!res || !res.ok) {
        res = await fetch('../data/state.json').catch(() => null);
      }
      if (res && res.ok) {
        const data = await res.json();
        currentState = data;
        updateUIWithState(data);
        log('โหลดข้อมูลตัวอย่างจากไฟล์ local data/state.json เรียบร้อย', 'system');
      }
    } catch (e) {
      // Silently ignore if running on non-server file protocol
    }
  }

  // =========================================================================
  // UI State Updates
  // =========================================================================
  function updateUIWithState(state) {
    if (!state) return;

    // 1. Commands
    if (state.commands) {
      const { relay1, relay2, relay3, relay4, led, mode, target_temp } = state.commands;
      const now = Date.now();

      // ป้องกันการเด้งกลับ (Hold Guard): หากเพิ่งกดสวิตช์บนหน้าเว็บไม่เกิน OPTIMISTIC_HOLD_MS จะไม่ยอมให้ข้อมูลเก่ามาทับ
      if (now - (optimisticLocks.relay1 || 0) >= OPTIMISTIC_HOLD_MS) {
        el.cmdRelay1.checked = !!relay1;
        el.relay1Label.textContent = relay1 ? 'ON' : 'OFF';
        el.relay1Label.className = `state-text ${relay1 ? 'active' : ''}`;
      }

      if (now - (optimisticLocks.relay2 || 0) >= OPTIMISTIC_HOLD_MS) {
        el.cmdRelay2.checked = !!relay2;
        el.relay2Label.textContent = relay2 ? 'ON' : 'OFF';
        el.relay2Label.className = `state-text ${relay2 ? 'active' : ''}`;
      }

      if (el.cmdRelay3 && el.relay3Label && now - (optimisticLocks.relay3 || 0) >= OPTIMISTIC_HOLD_MS) {
        el.cmdRelay3.checked = !!relay3;
        el.relay3Label.textContent = relay3 ? 'ON' : 'OFF';
        el.relay3Label.className = `state-text ${relay3 ? 'active' : ''}`;
      }

      if (el.cmdRelay4 && el.relay4Label && now - (optimisticLocks.relay4 || 0) >= OPTIMISTIC_HOLD_MS) {
        el.cmdRelay4.checked = !!relay4;
        el.relay4Label.textContent = relay4 ? 'ON' : 'OFF';
        el.relay4Label.className = `state-text ${relay4 ? 'active' : ''}`;
      }

      if (now - (optimisticLocks.led || 0) >= OPTIMISTIC_HOLD_MS) {
        el.cmdLed.checked = !!led;
        el.ledLabel.textContent = led ? 'ON' : 'OFF';
        el.ledLabel.className = `state-text ${led ? 'active' : ''}`;
      }

      if (mode === 'manual') {
        el.btnModeManual.classList.add('active');
        el.btnModeAuto.classList.remove('active');
      } else {
        el.btnModeAuto.classList.add('active');
        el.btnModeManual.classList.remove('active');
      }

      const isStandby = mode === 'standby';
      if (el.cmdServerStandby) {
        el.cmdServerStandby.checked = isStandby;
      }
      if (el.standbyStateLabel) {
        el.standbyStateLabel.textContent = isStandby ? 'พักระบบ (Standby)' : 'ทำงานปกติ';
        el.standbyStateLabel.className = `state-text ${isStandby ? 'standby' : 'active'}`;
      }
      if (isStandby) {
        if (pollIntervalId) {
          clearInterval(pollIntervalId);
          pollIntervalId = null;
        }
        el.syncIndicator.textContent = '⏸️ เซิร์ฟเวอร์พักการทำงาน (Standby)';
        el.statusBadge.className = 'status-badge standby';
        el.statusText.textContent = 'พักระบบ (Standby)';
      }

      if (target_temp !== undefined) {
        el.cmdTargetTemp.value = target_temp;
        el.targetTempVal.textContent = `${parseFloat(target_temp).toFixed(1)} °C`;
      }

      // อัปเดตสถานะการแสดงผลและแสงนีออนของ Relay Tiles ทันที
      updateRelayTilesVisuals();
    }

    // 2. Telemetry & ESP32 Relay Board Verification
    // ตรวจสอบจาก telemetry.last_seen เป็นหลัก (ไม่ตัดการเชื่อมต่อเมื่อ Dashboard ทำการบันทึกคำสั่ง)
    const hasLastSeen = !!(state.telemetry && state.telemetry.last_seen);

    if (hasLastSeen) {
      const { voltage, current, power, energy, frequency, pf, rssi, uptime_sec, last_seen, ip_address } = state.telemetry;
      const lastSeenDate = new Date(last_seen);
      if (el.teleLastSeen) el.teleLastSeen.textContent = lastSeenDate.toLocaleString('th-TH');

      const diffSeconds = (Date.now() - lastSeenDate.getTime()) / 1000;

      // บอร์ดรีเลย์ ESP32 ส่ง Telemetry ทุกๆ 45 วินาที ให้ Threshold เป็น 120 วินาทีเพื่อความเสถียร
      if (diffSeconds <= 120) {
        setDeviceOnline(true, `บอร์ดรีเลย์: ออนไลน์ (${Math.max(1, Math.round(diffSeconds))} วิที่แล้ว)`);
        if (el.pillRelayBoard) {
          el.pillRelayBoard.className = 'device-pill online';
          el.pillRelayBoard.textContent = 'ออนไลน์';
        }
        if (el.deviceRelaySub) el.deviceRelaySub.textContent = 'ทำงานปกติ (ส่งข้อมูลทุก 45 วิ)';
        setEspBanner('online', '🟢', 'บอร์ด ESP32 รีเลย์ & PZEM-004T ออนไลน์และส่งข้อมูลปกติ',
          `เชื่อมต่อกับ GitHub สำเร็จ ล่าสุดเมื่อ ${Math.max(1, Math.round(diffSeconds))} วินาทีที่แล้ว (${lastSeenDate.toLocaleTimeString('th-TH')})`);
      } else {
        setDeviceOnline(false, `บอร์ดรีเลย์: ออฟไลน์ (${formatTimeDiff(diffSeconds)})`);
        if (el.pillRelayBoard) {
          el.pillRelayBoard.className = 'device-pill offline';
          el.pillRelayBoard.textContent = 'ออฟไลน์';
        }
        if (el.deviceRelaySub) el.deviceRelaySub.textContent = `ขาดการติดต่อ (${formatTimeDiff(diffSeconds)})`;
        setEspBanner('offline', '🔴', 'บอร์ด ESP32 รีเลย์ ออฟไลน์ (ขาดการติดต่อ)',
          `ขาดการติดต่อจากบอร์ดมาแล้ว ${formatTimeDiff(diffSeconds)} (รายงานตัวล่าสุด: ${lastSeenDate.toLocaleTimeString('th-TH')})`);
      }

      if (el.teleIpDetail) el.teleIpDetail.textContent = ip_address || '--';
      if (el.teleRelayRssiVal) el.teleRelayRssiVal.textContent = rssi !== undefined ? rssi : '--';
      if (el.teleRelayUptimeVal) el.teleRelayUptimeVal.textContent = uptime_sec !== undefined ? formatUptime(uptime_sec) : '--';

      // แสดงค่าเซนเซอร์วัดพลังงานไฟฟ้า PZEM-004T จริงจากบอร์ด
      const vNum = parseFloat(voltage ?? 0);
      const cNum = parseFloat(current ?? 0);
      const pNum = parseFloat(power ?? 0);
      const eNum = parseFloat(energy ?? 0);
      const fNum = parseFloat(frequency ?? 0);
      const pfNum = parseFloat(pf ?? 0);

      if (el.teleVoltage) {
        el.teleVoltage.textContent = !Number.isNaN(vNum) ? vNum.toFixed(1) : '--.-';
      }
      if (el.voltageBar) {
        const vPct = Math.min(Math.max((vNum / 260) * 100, 0), 100);
        el.voltageBar.style.width = `${vPct}%`;
      }

      if (el.teleCurrent) {
        el.teleCurrent.textContent = !Number.isNaN(cNum) ? cNum.toFixed(3) : '-.---';
      }
      if (el.currentBar) {
        const cPct = Math.min(Math.max((cNum / 20) * 100, 0), 100);
        el.currentBar.style.width = `${cPct}%`;
      }

      if (el.telePower) {
        el.telePower.textContent = !Number.isNaN(pNum) ? pNum.toFixed(1) : '--.-';
      }
      if (el.powerBar) {
        const pPct = Math.min(Math.max((pNum / 3000) * 100, 0), 100);
        el.powerBar.style.width = `${pPct}%`;
      }

      if (el.teleEnergy) {
        el.teleEnergy.textContent = !Number.isNaN(eNum) ? eNum.toFixed(3) : '-.---';
      }

      if (el.teleFrequency) {
        el.teleFrequency.textContent = !Number.isNaN(fNum) ? fNum.toFixed(1) : '--.-';
      }

      if (el.telePf) {
        el.telePf.textContent = !Number.isNaN(pfNum) ? pfNum.toFixed(2) : '-.--';
      }
      if (el.pfBar) {
        const pfPct = Math.min(Math.max(pfNum * 100, 0), 100);
        el.pfBar.style.width = `${pfPct}%`;
      }

      if (el.glanceTemp) {
        el.glanceTemp.textContent = `${!Number.isNaN(vNum) ? vNum.toFixed(1) : '--.-'} V / ${!Number.isNaN(cNum) ? cNum.toFixed(3) : '-.---'} A`;
      }

      if (rssi !== undefined) {
        el.teleRssi.textContent = rssi;
        let qualityText = 'สัญญาณยอดเยี่ยม';
        if (rssi < -80) qualityText = 'สัญญาณอ่อนมาก';
        else if (rssi < -70) qualityText = 'สัญญาณปานกลาง';
        else if (rssi < -60) qualityText = 'สัญญาณดี';
        el.teleRssiQuality.textContent = qualityText;
        if (el.glanceWifiRssi) {
          el.glanceWifiRssi.textContent = `${!Number.isNaN(pNum) ? pNum.toFixed(1) : '--.-'} W | ${rssi} dBm`;
        }
      }

      if (uptime_sec !== undefined) {
        el.teleUptime.textContent = formatUptime(uptime_sec);
      }

      if (ip_address) {
        el.teleIp.textContent = ip_address;
      }
    } else {
      // ยังไม่เคยมีข้อมูลจากบอร์ดรีเลย์
      setDeviceOnline(false, 'บอร์ดรีเลย์: รอเชื่อมต่อ');
      if (el.pillRelayBoard) {
        el.pillRelayBoard.className = 'device-pill offline';
        el.pillRelayBoard.textContent = 'รอเชื่อมต่อ';
      }
      if (el.deviceRelaySub) el.deviceRelaySub.textContent = 'ยังไม่พบข้อมูลจากบอร์ดรีเลย์';
      if (el.teleIpDetail) el.teleIpDetail.textContent = '--';
      if (el.teleRelayRssiVal) el.teleRelayRssiVal.textContent = '--';
      if (el.teleRelayUptimeVal) el.teleRelayUptimeVal.textContent = '--';

      setEspBanner('waiting', '⏳', 'รอ ESP32 รีเลย์ & PZEM-004T เชื่อมต่อและส่งข้อมูลครั้งแรก',
        'ระบบไม่พบข้อมูลที่ส่งมาจากบอร์ด ESP32 รีเลย์ ค่าเซนเซอร์วัดพลังงานจะเริ่มแสดงเมื่อบอร์ดเริ่มทำงานจริงเท่านั้น');

      if (el.teleVoltage) el.teleVoltage.textContent = '--.-';
      if (el.voltageBar) el.voltageBar.style.width = '0%';
      if (el.teleCurrent) el.teleCurrent.textContent = '-.---';
      if (el.currentBar) el.currentBar.style.width = '0%';
      if (el.telePower) el.telePower.textContent = '--.-';
      if (el.powerBar) el.powerBar.style.width = '0%';
      if (el.teleEnergy) el.teleEnergy.textContent = '-.---';
      if (el.teleFrequency) el.teleFrequency.textContent = '--.-';
      if (el.telePf) el.telePf.textContent = '-.--';
      if (el.pfBar) el.pfBar.style.width = '0%';
      el.teleRssi.textContent = '--';
      el.teleRssiQuality.textContent = 'ยังไม่พบสัญญาณจากบอร์ด';
      el.teleUptime.textContent = '--';
      el.teleIp.textContent = 'รอเชื่อมต่อ';
      if (el.teleLastSeen) el.teleLastSeen.textContent = 'ยังไม่เคยเชื่อมต่อจริง';
      if (el.glanceTemp) el.glanceTemp.textContent = '--.- V / -.--- A';
      if (el.glanceWifiRssi) el.glanceWifiRssi.textContent = '--.- W | -- dBm';
    }

    // 3. Touchscreen Display Board Status (ESP32 LVGL)
    if (state.display && state.display.last_seen) {
      const dispLastSeen = new Date(state.display.last_seen);
      const dispDiffSec = (Date.now() - dispLastSeen.getTime()) / 1000;
      const isDispOnline = dispDiffSec <= 90 && state.display.online !== false;

      if (isDispOnline) {
        setDisplayOnline(true, `จอสัมผัส: พร้อมใช้งาน (${Math.max(1, Math.round(dispDiffSec))} วิที่แล้ว)`);
        if (el.pillDisplayBoard) {
          el.pillDisplayBoard.className = 'device-pill online';
          el.pillDisplayBoard.textContent = 'พร้อมใช้งาน';
        }
        if (el.deviceDisplaySub) el.deviceDisplaySub.textContent = 'พร้อมใช้งาน (ST7796 Touchscreen)';
      } else {
        setDisplayOnline(false, `จอสัมผัส: ออฟไลน์ (${formatTimeDiff(dispDiffSec)})`);
        if (el.pillDisplayBoard) {
          el.pillDisplayBoard.className = 'device-pill offline';
          el.pillDisplayBoard.textContent = 'ออฟไลน์';
        }
        if (el.deviceDisplaySub) el.deviceDisplaySub.textContent = `ขาดการติดต่อ (${formatTimeDiff(dispDiffSec)})`;
      }

      if (el.teleDispIp) el.teleDispIp.textContent = state.display.ip_address || '--';
      if (el.teleDispRssi) el.teleDispRssi.textContent = state.display.rssi !== undefined ? state.display.rssi : '--';
      if (el.teleDispAction) {
        el.teleDispAction.textContent = state.display.last_action || (state.meta && state.meta.updated_by === 'display_touch' ? 'กดสัมผัสหน้าจอ' : 'พร้อมรับคำสั่ง');
      }
    } else {
      setDisplayOnline(false, 'จอสัมผัส: รอเชื่อมต่อ');
      if (el.pillDisplayBoard) {
        el.pillDisplayBoard.className = 'device-pill offline';
        el.pillDisplayBoard.textContent = 'รอเชื่อมต่อ';
      }
      if (el.deviceDisplaySub) el.deviceDisplaySub.textContent = 'ยังไม่พบข้อมูลจากจอสัมผัส ESP32_LVGL';
      if (el.teleDispIp) el.teleDispIp.textContent = '--';
      if (el.teleDispRssi) el.teleDispRssi.textContent = '--';
      if (el.teleDispAction) el.teleDispAction.textContent = '--';
    }

    // 4. Meta Information (Updated by & Commit SHA)
    if (el.teleUpdatedBy) {
      const updatedBy = state.meta && state.meta.updated_by ? state.meta.updated_by : '';
      if (updatedBy === 'display_touch') {
        el.teleUpdatedBy.innerHTML = '<span class="badge-actor display">🖥️ จอสัมผัส ESP32_LVGL</span>';
      } else if (updatedBy === 'web_dashboard') {
        el.teleUpdatedBy.innerHTML = '<span class="badge-actor web">🌐 หน้าเว็บ Dashboard</span>';
      } else if (updatedBy === 'esp32_relay') {
        el.teleUpdatedBy.innerHTML = '<span class="badge-actor relay">🔌 บอร์ดรีเลย์ ESP32</span>';
      } else if (updatedBy) {
        el.teleUpdatedBy.textContent = updatedBy;
      } else {
        el.teleUpdatedBy.textContent = 'ระบบ';
      }
    }

    if (currentSha && el.teleSha) {
      el.teleSha.textContent = currentSha;
    }
  }

  function setDeviceOnline(isOnline, reason) {
    if (!el.statusBadge) return;
    if (isOnline) {
      el.statusBadge.className = 'status-badge online';
      if (el.statusText) el.statusText.textContent = reason || 'บอร์ดรีเลย์: ออนไลน์';
    } else {
      el.statusBadge.className = 'status-badge offline';
      if (el.statusText) el.statusText.textContent = reason || 'บอร์ดรีเลย์: ออฟไลน์';
    }
  }

  function setDisplayOnline(isOnline, reason) {
    if (!el.displayStatusBadge) return;
    if (isOnline) {
      el.displayStatusBadge.className = 'status-badge online';
      if (el.displayStatusText) el.displayStatusText.textContent = reason || 'จอสัมผัส: พร้อมใช้งาน';
    } else {
      el.displayStatusBadge.className = 'status-badge offline';
      if (el.displayStatusText) el.displayStatusText.textContent = reason || 'จอสัมผัส: ออฟไลน์';
    }
  }

  function formatRelaySummary(cmds) {
    if (!cmds) return '';
    return `R1:${cmds.relay1 ? 'ON' : 'OFF'} | R2:${cmds.relay2 ? 'ON' : 'OFF'} | R3:${cmds.relay3 ? 'ON' : 'OFF'} | R4:${cmds.relay4 ? 'ON' : 'OFF'}`;
  }

  function setEspBanner(status, icon, title, desc) {
    if (!el.espBanner) return;
    el.espBanner.className = `esp-status-banner ${status}`;
    if (el.espIcon) el.espIcon.textContent = icon;
    if (el.espTitle) el.espTitle.textContent = title;
    if (el.espDesc) el.espDesc.textContent = desc;
  }

  // Helper: อัปเดตกราฟิกและแสงนีออนของ Relay Tiles และ Glance Bar
  function updateRelayTilesVisuals() {
    let activeCount = 0;
    [1, 2, 3, 4].forEach(i => {
      const chk = el[`cmdRelay${i}`];
      const card = el[`relayCard${i}`];
      if (chk && card) {
        if (chk.checked) {
          card.classList.add('is-on');
          activeCount++;
        } else {
          card.classList.remove('is-on');
        }
      }
    });
    if (el.glanceActiveRelays) {
      el.glanceActiveRelays.textContent = `${activeCount} / 4 ช่อง`;
    }
  }

  // Helper: ตั้งค่ารีเลย์ทุกช่องพร้อมกัน
  function setAllRelays(state) {
    const now = Date.now();
    [1, 2, 3, 4].forEach(i => {
      optimisticLocks[`relay${i}`] = now;
      const chk = el[`cmdRelay${i}`];
      const lbl = el[`relay${i}Label`];
      if (chk && lbl) {
        chk.checked = state;
        lbl.textContent = state ? 'ON' : 'OFF';
        lbl.className = `state-text ${state ? 'active' : ''}`;
      }
    });
    updateRelayTilesVisuals();
  }

  // =========================================================================
  // Event Listeners
  // =========================================================================
  function bindEvents() {
    // Switch Toggles (ส่งคำสั่งทันทีแบบเรียลไทม์ พร้อม Cooldown Guard ป้องกันเด้งกลับ)
    el.cmdRelay1.addEventListener('change', () => {
      optimisticLocks.relay1 = Date.now();
      const on = el.cmdRelay1.checked;
      el.relay1Label.textContent = on ? 'ON' : 'OFF';
      el.relay1Label.className = `state-text ${on ? 'active' : ''}`;
      updateRelayTilesVisuals();
      scheduleAutoCommit();
    });

    el.cmdRelay2.addEventListener('change', () => {
      optimisticLocks.relay2 = Date.now();
      const on = el.cmdRelay2.checked;
      el.relay2Label.textContent = on ? 'ON' : 'OFF';
      el.relay2Label.className = `state-text ${on ? 'active' : ''}`;
      updateRelayTilesVisuals();
      scheduleAutoCommit();
    });

    if (el.cmdRelay3) {
      el.cmdRelay3.addEventListener('change', () => {
        optimisticLocks.relay3 = Date.now();
        const on = el.cmdRelay3.checked;
        el.relay3Label.textContent = on ? 'ON' : 'OFF';
        el.relay3Label.className = `state-text ${on ? 'active' : ''}`;
        updateRelayTilesVisuals();
        scheduleAutoCommit();
      });
    }

    if (el.cmdRelay4) {
      el.cmdRelay4.addEventListener('change', () => {
        optimisticLocks.relay4 = Date.now();
        const on = el.cmdRelay4.checked;
        el.relay4Label.textContent = on ? 'ON' : 'OFF';
        el.relay4Label.className = `state-text ${on ? 'active' : ''}`;
        updateRelayTilesVisuals();
        scheduleAutoCommit();
      });
    }

    // Quick Actions
    if (el.btnTurnAllOn) {
      el.btnTurnAllOn.addEventListener('click', () => {
        setAllRelays(true);
        scheduleAutoCommit();
        log('สั่งเปิดรีเลย์ทั้ง 4 ช่องทันที', 'normal');
      });
    }

    if (el.btnTurnAllOff) {
      el.btnTurnAllOff.addEventListener('click', () => {
        setAllRelays(false);
        scheduleAutoCommit();
        log('สั่งปิดรีเลย์ทั้ง 4 ช่องทันที', 'normal');
      });
    }

    if (el.btnTestAllRelays) {
      el.btnTestAllRelays.addEventListener('click', async () => {
        log('🧪 เริ่มสั่งทดสอบวงจรรีเลย์ 4 ช่อง (Self-Test Sequence)...', 'system');
        const isStandby = el.cmdServerStandby ? el.cmdServerStandby.checked : false;
        const mode = isStandby ? 'standby' : (el.btnModeAuto.classList.contains('active') ? 'auto' : 'manual');
        const testCommands = {
          relay1: false,
          relay2: false,
          relay3: false,
          relay4: false,
          led: el.cmdLed.checked,
          test_relays: true,
          mode: mode,
          target_temp: parseFloat(el.cmdTargetTemp.value)
        };
        await commitCommands(testCommands);
      });
    }

    el.cmdLed.addEventListener('change', () => {
      optimisticLocks.led = Date.now();
      const on = el.cmdLed.checked;
      el.ledLabel.textContent = on ? 'ON' : 'OFF';
      el.ledLabel.className = `state-text ${on ? 'active' : ''}`;
      scheduleAutoCommit();
    });

    // Mode Buttons
    el.btnModeAuto.addEventListener('click', () => {
      el.btnModeAuto.classList.add('active');
      el.btnModeManual.classList.remove('active');
      scheduleAutoCommit();
    });

    el.btnModeManual.addEventListener('click', () => {
      el.btnModeManual.classList.add('active');
      el.btnModeAuto.classList.remove('active');
      scheduleAutoCommit();
    });

    // Server Standby Switch
    if (el.cmdServerStandby) {
      el.cmdServerStandby.addEventListener('change', () => {
        const isStandby = el.cmdServerStandby.checked;
        if (el.standbyStateLabel) {
          el.standbyStateLabel.textContent = isStandby ? 'พักระบบ (Standby)' : 'ทำงานปกติ';
          el.standbyStateLabel.className = `state-text ${isStandby ? 'standby' : 'active'}`;
        }
        if (isStandby) {
          setAllRelays(false);
          el.cmdLed.checked = false;
          el.ledLabel.textContent = 'OFF';
          el.ledLabel.className = 'state-text';

          if (pollIntervalId) {
            clearInterval(pollIntervalId);
            pollIntervalId = null;
          }
          el.syncIndicator.textContent = '⏸️ เซิร์ฟเวอร์พักการทำงาน (Standby)';
          log('เปิดโหมดพักเซิร์ฟเวอร์ (Standby)', 'warn');
        } else {
          setupPolling();
          el.syncIndicator.textContent = '🟢 เซิร์ฟเวอร์ทำงานปกติ';
          log('ปิดโหมดพักเซิร์ฟเวอร์: กลับสู่การทำงานปกติ', 'system');
        }
        scheduleAutoCommit();
      });
    }

    // Target Temp Slider
    el.cmdTargetTemp.addEventListener('change', (e) => {
      el.targetTempVal.textContent = `${parseFloat(e.target.value).toFixed(1)} °C`;
      scheduleAutoCommit();
    });
    el.cmdTargetTemp.addEventListener('input', (e) => {
      el.targetTempVal.textContent = `${parseFloat(e.target.value).toFixed(1)} °C`;
    });

    // Silent Mode Toggle Listener
    if (el.chkSilentMode) {
      el.chkSilentMode.addEventListener('change', () => {
        const isSilent = el.chkSilentMode.checked;
        if (el.silentModeLabel) {
          el.silentModeLabel.textContent = isSilent
            ? '🔕 ส่งแบบเงียบ (Silent Mode - ไม่แจ้งเตือนเข้าอีเมล)'
            : '🔔 ส่งพร้อมแจ้งเตือนปกติ (อาจมีอีเมลจาก GitHub)';
        }
        log(isSilent ? 'เปิดโหมดส่งแบบเงียบ (ไม่ส่งอีเมลแจ้งเตือน)' : 'ปิดโหมดส่งแบบเงียบ (จะส่งแจ้งเตือนตามปกติ)', 'normal');
      });
    }

    // Header Refresh Action
    el.btnRefresh.addEventListener('click', () => {
      fetchState();
    });

    // ESP32 Live Verification Button
    if (el.btnVerifyEsp) {
      el.btnVerifyEsp.addEventListener('click', async () => {
        const svg = el.btnVerifyEsp.querySelector('svg');
        if (svg) svg.classList.add('spinning');
        log('กำลังตรวจสอบสถานะการออนไลน์ของบอร์ด ESP32 จาก GitHub API...', 'system');
        await fetchState();
        setTimeout(() => {
          if (svg) svg.classList.remove('spinning');
        }, 600);
      });
    }

    // Settings Modal
    el.btnOpenSettings.addEventListener('click', openModal);
    el.btnCloseModal.addEventListener('click', closeModal);
    el.modal.addEventListener('click', (e) => {
      if (e.target === el.modal) closeModal();
    });

    el.btnToggleToken.addEventListener('click', () => {
      const type = el.cfgToken.type === 'password' ? 'text' : 'password';
      el.cfgToken.type = type;
      el.btnToggleToken.textContent = type === 'password' ? '👁️' : '🔒';
    });

    if (el.btnToggleS3Key && el.cfgS3Key) {
      el.btnToggleS3Key.addEventListener('click', () => {
        const type = el.cfgS3Key.type === 'password' ? 'text' : 'password';
        el.cfgS3Key.type = type;
        el.btnToggleS3Key.textContent = type === 'password' ? '👁️' : '🔒';
      });
    }

    if (el.btnTestS3) {
      el.btnTestS3.addEventListener('click', testS3ConnectionModal);
    }

    bindS3Events();

    el.btnSaveSettings.addEventListener('click', saveConfig);

    el.btnTestConn.addEventListener('click', async () => {
      const owner = el.cfgOwner.value.trim();
      const repo = el.cfgRepo.value.trim();
      const branch = el.cfgBranch.value.trim() || 'main';
      const token = el.cfgToken.value.trim();

      if (!owner || !repo) {
        alert('กรุณากรอก Repository Owner และ Name ให้ครบถ้วน');
        return;
      }

      el.btnTestConn.disabled = true;
      el.btnTestConn.innerHTML = `<span>กำลังตรวจสอบ...</span>`;

      try {
        const testHeaders = {
          'Accept': 'application/vnd.github+json',
          'X-GitHub-Api-Version': '2022-11-28'
        };
        if (token) testHeaders['Authorization'] = `Bearer ${token}`;

        const res = await fetch(`https://api.github.com/repos/${owner}/${repo}`, {
          headers: testHeaders
        });

        if (res.ok) {
          const repoData = await res.json();
          alert(`เชื่อมต่อ GitHub Repository สำเร็จ!\nชื่อ: ${repoData.full_name}\nความเป็นส่วนตัว: ${repoData.private ? 'Private (ส่วนตัว)' : 'Public (สาธารณะ)'}`);
        } else {
          alert(`เชื่อมต่อไม่สำเร็จ: HTTP ${res.status}\nกรุณาตรวจสอบชื่อ Repository หรือ Token`);
        }
      } catch (err) {
        alert(`เกิดข้อผิดพลาดในการเชื่อมต่อ: ${err.message}`);
      } finally {
        el.btnTestConn.disabled = false;
        el.btnTestConn.innerHTML = `<span>ทดสอบการเชื่อมต่อ</span>`;
      }
    });

    // Clear Log
    el.btnClearLog.addEventListener('click', () => {
      el.logConsole.innerHTML = '';
      log('ล้างบันทึกเรียบร้อย', 'system');
    });
  }

  function markUncommitted() {
    el.syncIndicator.textContent = '⚠️ มีคำสั่งที่ยังไม่ได้บันทึก (กดปุ่มบันทึกด้านล่าง)';
  }

  function openModal() {
    el.modal.classList.add('active');
  }

  function closeModal() {
    el.modal.classList.remove('active');
  }

  function setupPolling() {
    if (pollIntervalId) {
      clearInterval(pollIntervalId);
      pollIntervalId = null;
    }

    const interval = parseInt(config.interval, 10);
    if (interval > 0) {
      pollIntervalId = setInterval(() => {
        // Only poll if not currently committing
        if (!isCommitting) {
          fetchState();
        }
      }, interval);
    }
  }

  // =========================================================================
  // Helpers
  // =========================================================================
  function log(message, type = 'normal') {
    const time = new Date().toLocaleTimeString('th-TH');
    const entry = document.createElement('div');
    entry.className = `log-entry ${type}`;
    entry.textContent = `[${time}] ${message}`;
    el.logConsole.appendChild(entry);
    el.logConsole.scrollTop = el.logConsole.scrollHeight;
  }

  function formatUptime(seconds) {
    const s = parseInt(seconds, 10) || 0;
    const hrs = Math.floor(s / 3600);
    const mins = Math.floor((s % 3600) / 60);
    const secs = s % 60;
    return `${hrs}h ${mins.toString().padStart(2, '0')}m ${secs.toString().padStart(2, '0')}s`;
  }

  function formatTimeDiff(seconds) {
    if (seconds < 60) return `${Math.floor(seconds)} วินาที`;
    if (seconds < 3600) return `${Math.floor(seconds / 60)} นาที`;
    return `${Math.floor(seconds / 3600)} ชั่วโมง`;
  }

  // Base64 UTF-8 Encoding/Decoding for GitHub API
  function encodeBase64Utf8(str) {
    return btoa(unescape(encodeURIComponent(str)));
  }

  function decodeBase64Utf8(base64) {
    // Remove newline characters from GitHub base64
    const cleanBase64 = base64.replace(/\s/g, '');
    return decodeURIComponent(escape(atob(cleanBase64)));
  }

  // =========================================================================
  // ESP32-S3 IoT Data Server Integration (http://192.168.1.200)
  // =========================================================================
  function getS3ServerUrl() {
    return (config.s3Url || SERVER).trim().replace(/\/+$/, '');
  }

  function getS3ApiKey() {
    return (config.s3Key || API_KEY).trim();
  }

  function nextS3Seq() {
    const prev = parseInt(localStorage.getItem(S3_SEQ_KEY) || '0', 10) || 0;
    const next = prev + 1;
    localStorage.setItem(S3_SEQ_KEY, String(next));
    return next;
  }

  async function fetchWithTimeout(url, options = {}, timeoutMs = 4500) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), timeoutMs);
    try {
      return await fetch(url, { ...options, signal: controller.signal });
    } finally {
      clearTimeout(timer);
    }
  }

  // 1) ส่งข้อมูลจาก Web App ไปเก็บที่ ESP32-S3
  async function saveToEsp32(deviceId, seq, dataObj) {
    const serverUrl = getS3ServerUrl();
    const apiKey = getS3ApiKey();
    const res = await fetchWithTimeout(`${serverUrl}/api/v1/ingest`, {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        "X-API-Key": apiKey,
      },
      body: JSON.stringify({ dev: deviceId, seq, data: dataObj }),
    });
    if (!res.ok) {
      throw new Error(`ESP32-S3 ingest HTTP ${res.status}: ${await res.text()}`);
    }
    return res.json();
  }

  // 2) ดึงข้อมูลล่าสุดมาแสดง / เรียงใน Web App
  async function getRecentRecords(limit = 50) {
    const serverUrl = getS3ServerUrl();
    const apiKey = getS3ApiKey();
    const res = await fetchWithTimeout(`${serverUrl}/api/v1/recent?limit=${limit}`, {
      headers: { "X-API-Key": apiKey },
    });
    if (!res.ok) {
      throw new Error(`ESP32-S3 recent HTTP ${res.status}: ${await res.text()}`);
    }
    const json = await res.json();
    return json.records || []; // Array เรียงจากใหม่ไปเก่าแล้ว
  }

  // 3) ดึงข้อมูลทั้งเดือน (NDJSON) มาแปลงเป็น Array เพื่อ Sort / Filter / ทำกราฟ
  async function getMonthlyData(filename = "2026-11.ndjson") {
    const serverUrl = getS3ServerUrl();
    const apiKey = getS3ApiKey();
    const res = await fetchWithTimeout(`${serverUrl}/api/v1/export?file=${encodeURIComponent(filename)}`, {
      headers: { "X-API-Key": apiKey },
    }, 10000);
    if (!res.ok) {
      throw new Error(`ESP32-S3 export HTTP ${res.status}: ${await res.text()}`);
    }
    const text = await res.text();
    return text
      .split("\n")
      .filter(Boolean)
      .map((line) => {
        try {
          return JSON.parse(line);
        } catch {
          return null;
        }
      })
      .filter(Boolean);
  }

  // Expose core S3 API functions globally for external/console integration
  window.saveToEsp32 = saveToEsp32;
  window.getRecentRecords = getRecentRecords;
  window.getMonthlyData = getMonthlyData;

  function initS3Integration() {
    if (s3PollIntervalId) {
      clearInterval(s3PollIntervalId);
      s3PollIntervalId = null;
    }

    if (!config.s3Enabled) {
      setS3OnlineUI(false, 'S3 Server: ปิดใช้งาน', 'ปิดการเชื่อมต่อในหน้าตั้งค่า');
      if (el.s3RecentTbody) {
        el.s3RecentTbody.innerHTML = '<tr><td colspan="4" class="s3-empty-cell">ปิดการเชื่อมต่อ ESP32-S3 ไว้ในตั้งค่า</td></tr>';
      }
      return;
    }

    refreshS3All(false);
    s3PollIntervalId = setInterval(() => {
      refreshS3All(true);
    }, 10000);
  }

  function setS3OnlineUI(online, badgeMsg, subMsg) {
    s3Online = online;
    if (el.s3StatusBadge) {
      el.s3StatusBadge.className = `status-badge ${online ? 'online' : 'offline'}`;
    }
    if (el.s3StatusText) {
      el.s3StatusText.textContent = badgeMsg || (online ? 'S3 Server: ออนไลน์' : 'S3 Server: ออฟไลน์');
    }
    if (el.pillS3Server) {
      el.pillS3Server.className = `device-pill ${online ? 'online' : 'offline'}`;
      el.pillS3Server.textContent = online ? 'ออนไลน์' : 'ออฟไลน์';
    }
    if (el.deviceS3Sub && subMsg) {
      el.deviceS3Sub.textContent = subMsg;
    }
  }

  function fmtBytes(bytes) {
    const b = Number(bytes) || 0;
    if (b >= 1048576) return `${(b / 1048576).toFixed(2)} MB`;
    if (b >= 1024) return `${(b / 1024).toFixed(1)} KB`;
    return `${b} B`;
  }

  async function refreshS3All(silent = true) {
    if (!config.s3Enabled) return;
    const serverUrl = getS3ServerUrl();

    try {
      // 1. Check Health
      const healthRes = await fetchWithTimeout(`${serverUrl}/api/v1/health`, {}, 3500);
      if (!healthRes.ok) {
        throw new Error(`Health HTTP ${healthRes.status}`);
      }
      const h = await healthRes.json();

      const flashPct = h.flash_total ? ((h.flash_used / h.flash_total) * 100).toFixed(1) : '0.0';
      setS3OnlineUI(
        true,
        `S3 Server: ออนไลน์ (${h.rssi ?? '--'} dBm)`,
        `${h.fw || 'ESP32-S3 Server'} v${h.ver || '1.0'} (${h.mdns ? h.mdns + '.local' : h.ip})`
      );

      if (el.teleS3Ip) el.teleS3Ip.textContent = h.ip || serverUrl;
      if (el.teleS3Rssi) el.teleS3Rssi.textContent = h.rssi !== undefined ? h.rssi : '--';
      if (el.teleS3Flash) el.teleS3Flash.textContent = `${flashPct}% (${fmtBytes(h.flash_used)})`;
      if (el.teleS3Written) el.teleS3Written.textContent = Number(h.written || 0).toLocaleString();

      if (el.s3StatNet) el.s3StatNet.textContent = `${h.ip || '--'} | ${h.rssi ?? '--'} dBm`;
      if (el.s3StatFlash) el.s3StatFlash.textContent = `${fmtBytes(h.flash_used)} / ${fmtBytes(h.flash_total)} (${flashPct}%)`;
      if (el.s3StatMem) el.s3StatMem.textContent = `${fmtBytes(h.free_heap)} / PSRAM ${fmtBytes(h.free_psram)}`;
      if (el.s3StatPipe) el.s3StatPipe.textContent = `${h.ingested || 0} / ${h.written || 0} / ${h.dropped || 0}`;

      // ซิงค์เวลาให้ ESP32-S3 อัตโนมัติหากบอร์ดยังไม่ได้ซิงค์เวลา
      if (!h.time_synced && !s3TimeSyncedOnce) {
        s3TimeSyncedOnce = true;
        fetchWithTimeout(`${serverUrl}/api/v1/system/time`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json', 'X-API-Key': getS3ApiKey() },
          body: JSON.stringify({ epoch: Math.floor(Date.now() / 1000) })
        }).catch(() => {});
      }

      // 2. Load Recent Records & File List in parallel
      const limit = el.s3RecentLimit ? (parseInt(el.s3RecentLimit.value, 10) || 50) : 50;
      const [records, filesRes] = await Promise.all([
        getRecentRecords(limit),
        fetchWithTimeout(`${serverUrl}/api/v1/files`, { headers: { 'X-API-Key': getS3ApiKey() } }, 4000).catch(() => null)
      ]);

      s3RecentCache = Array.isArray(records) ? records : [];
      if (el.navHistoryBadge) {
        el.navHistoryBadge.textContent = String(s3RecentCache.length);
      }
      populateDeviceFilter(el.s3RecentDevFilter, s3RecentCache);
      renderRecentRecordsTable();

      if (filesRes && filesRes.ok) {
        const filesData = await filesRes.json();
        populateS3FilesDropdown(filesData.files || []);
      }

      if (!silent) {
        log(`เชื่อมต่อ ESP32-S3 สำเร็จ (${serverUrl}) ดึงข้อมูลล่าสุด ${s3RecentCache.length} รายการ`, 'success');
      }
    } catch (err) {
      const isMixedContent = window.location.protocol === 'https:' && serverUrl.startsWith('http://');
      const hint = isMixedContent
        ? 'เบราว์เซอร์ HTTPS บล็อก HTTP ในวงแลน (แนะนำเปิดผ่านไฟล์ในเครื่องหรืออนุญาต Insecure Content)'
        : `ไม่สามารถติดต่อ ${serverUrl} (ตรวจสอบว่าอยู่ใน Wi-Fi วงเดียวกัน)`;
      setS3OnlineUI(false, 'S3 Server: ออฟไลน์', hint);
      if (el.s3StatNet) el.s3StatNet.textContent = 'ออฟไลน์ / ไม่พบเซิร์ฟเวอร์ในวงแลน';
      if (el.s3RecentTbody && s3RecentCache.length === 0) {
        el.s3RecentTbody.innerHTML = `<tr><td colspan="4" class="s3-empty-cell">${escapeHtml(hint)}</td></tr>`;
      }
      if (!silent) {
        log(`ติดต่อ ESP32-S3 ไม่สำเร็จ: ${hint}`, 'warn');
      }
    }
  }

  async function autoLogWebCommandToS3(commands, isStandby) {
    try {
      const seq = nextS3Seq();
      const payload = {
        event: isStandby ? 'standby' : (commands.test_relays ? 'self_test' : 'web_command'),
        relay1: !!commands.relay1,
        relay2: !!commands.relay2,
        relay3: !!commands.relay3,
        relay4: !!commands.relay4,
        led: !!commands.led,
        mode: commands.mode || 'manual',
        target_temp: Number(commands.target_temp || 25)
      };
      if (currentState && currentState.telemetry) {
        const t = currentState.telemetry;
        if (t.voltage !== undefined) payload.voltage = Number(t.voltage);
        if (t.current !== undefined) payload.current = Number(t.current);
        if (t.power !== undefined) payload.power = Number(t.power);
        if (t.energy !== undefined) payload.energy = Number(t.energy);
        if (t.frequency !== undefined) payload.frequency = Number(t.frequency);
        if (t.pf !== undefined) payload.pf = Number(t.pf);
      }
      await saveToEsp32('web-dashboard', seq, payload);
      log(`🗄️ บันทึกคำสั่งลง ESP32-S3 สำเร็จ (Seq #${seq})`, 'system');
      setTimeout(() => refreshS3All(true), 350);
    } catch (e) {
      // ไม่ขัดจังหวะการสั่งงานผ่าน GitHub หากอยู่นอกวงแลน
      console.warn('Auto-log to ESP32-S3 skipped:', e.message);
    }
  }

  async function maybeBridgeTelemetryToS3(state) {
    if (!config.s3Enabled || !config.s3AutoLog || !s3Online) return;
    if (!state || !state.telemetry || !state.telemetry.last_seen) return;

    const seenIso = state.telemetry.last_seen;
    if (lastBridgedTelemetrySeen === null) {
      // ครั้งแรกที่เปิดหน้าเว็บ ให้จำค่าไว้ก่อนเพื่อไม่ส่งข้อมูลเก่าซ้ำ
      lastBridgedTelemetrySeen = seenIso;
      return;
    }
    if (seenIso === lastBridgedTelemetrySeen) return;
    lastBridgedTelemetrySeen = seenIso;

    // หาก ESP32-S3 ดึงข้อมูลจาก GitHub เอง หรือบอร์ดรีเลย์ส่งตรงเข้า ESP32-S3 ภายใน 90 วินาที ไม่ต้องส่งซ้ำจากหน้าเว็บ
    const nowSec = Math.floor(Date.now() / 1000);
    const hasDirectOrS3Pull = s3RecentCache.some(
      (r) => (r.dev === 'esp32-relay-x4' || r.dev === 'github-sync' || r.dev === 'github-relay') && r.ts && Math.abs(nowSec - r.ts) < 90
    );
    if (hasDirectOrS3Pull) return;

    try {
      const seq = nextS3Seq();
      const cmds = state.commands || {};
      const t = state.telemetry;
      await saveToEsp32('esp32-relay-sync', seq, {
        event: 'pzem_telemetry',
        voltage: Number(t.voltage ?? 0),
        current: Number(t.current ?? 0),
        power: Number(t.power ?? 0),
        energy: Number(t.energy ?? 0),
        frequency: Number(t.frequency ?? 0),
        pf: Number(t.pf ?? 0),
        rssi: Number(t.rssi ?? 0),
        relay1: !!cmds.relay1,
        relay2: !!cmds.relay2,
        relay3: !!cmds.relay3,
        relay4: !!cmds.relay4,
        led: !!cmds.led
      });
      setTimeout(() => refreshS3All(true), 350);
    } catch (e) {
      console.warn('Telemetry bridge to S3 failed:', e.message);
    }
  }

  async function saveCurrentSnapshotToS3() {
    if (el.btnS3SaveNow) el.btnS3SaveNow.disabled = true;
    try {
      const seq = nextS3Seq();
      const tele = (currentState && currentState.telemetry) ? currentState.telemetry : {};
      const dataObj = {
        event: 'manual_snapshot',
        voltage: tele.voltage !== undefined ? Number(tele.voltage) : 0,
        current: tele.current !== undefined ? Number(tele.current) : 0,
        power: tele.power !== undefined ? Number(tele.power) : 0,
        energy: tele.energy !== undefined ? Number(tele.energy) : 0,
        frequency: tele.frequency !== undefined ? Number(tele.frequency) : 0,
        pf: tele.pf !== undefined ? Number(tele.pf) : 0,
        relay1: el.cmdRelay1 ? el.cmdRelay1.checked : false,
        relay2: el.cmdRelay2 ? el.cmdRelay2.checked : false,
        relay3: el.cmdRelay3 ? el.cmdRelay3.checked : false,
        relay4: el.cmdRelay4 ? el.cmdRelay4.checked : false,
        led: el.cmdLed ? el.cmdLed.checked : false,
        mode: el.btnModeAuto && el.btnModeAuto.classList.contains('active') ? 'auto' : 'manual',
        rssi: tele.rssi !== undefined ? Number(tele.rssi) : null
      };
      await saveToEsp32('web-dashboard', seq, dataObj);
      log(`💾 บันทึกสถานะปัจจุบันลง ESP32-S3 สำเร็จ (Seq #${seq})`, 'success');
      await refreshS3All(true);
    } catch (err) {
      log(`บันทึกลง ESP32-S3 ไม่สำเร็จ: ${err.message}`, 'error');
    } finally {
      if (el.btnS3SaveNow) el.btnS3SaveNow.disabled = false;
    }
  }

  function populateDeviceFilter(selectEl, records) {
    if (!selectEl) return;
    const prevVal = selectEl.value || 'all';
    const devs = Array.from(new Set(records.map((r) => r.dev).filter(Boolean))).sort();
    selectEl.innerHTML = '<option value="all">ทั้งหมด (All Devices)</option>' +
      devs.map((d) => `<option value="${escapeHtml(d)}">${escapeHtml(d)}</option>`).join('');
    if (devs.includes(prevVal)) {
      selectEl.value = prevVal;
    }
  }

  function populateS3FilesDropdown(files) {
    if (!el.s3MonthlyFileSelect) return;
    const prev = el.s3MonthlyFileSelect.value;
    if (!files.length) {
      el.s3MonthlyFileSelect.innerHTML = '<option value="">-- ยังไม่มีไฟล์ใน /data --</option>';
      return;
    }
    const sorted = [...files].sort((a, b) => String(b.name).localeCompare(String(a.name)));
    el.s3MonthlyFileSelect.innerHTML = '<option value="">-- เลือกไฟล์จากเซิร์ฟเวอร์ --</option>' +
      sorted.map((f) => `<option value="${escapeHtml(f.name)}">${escapeHtml(f.name)} (${fmtBytes(f.size)})</option>`).join('');
    if (prev && sorted.some((f) => f.name === prev)) {
      el.s3MonthlyFileSelect.value = prev;
    } else if (sorted[0] && el.s3MonthlyFilename) {
      el.s3MonthlyFileSelect.value = sorted[0].name;
      el.s3MonthlyFilename.value = sorted[0].name;
    }
  }

  function formatS3RecordTime(rec) {
    if (rec.synced && rec.ts > 0) {
      return new Date(rec.ts * 1000).toLocaleString('th-TH');
    }
    if (rec.ts > 1700000000) {
      return new Date(rec.ts * 1000).toLocaleString('th-TH');
    }
    return `Uptime ${Math.floor((rec.up || 0) / 1000)}s`;
  }

  function formatS3PayloadTags(data) {
    if (!data || typeof data !== 'object') {
      return `<span class="s3-tag">${escapeHtml(String(data ?? '-'))}</span>`;
    }
    const tags = [];
    if (data.event) {
      tags.push(`<span class="s3-tag">${escapeHtml(data.event)}</span>`);
    }
    if (data.action) {
      tags.push(`<span class="s3-tag">${escapeHtml(data.action)}</span>`);
    }
    if (data.voltage !== undefined && data.voltage !== null) {
      tags.push(`<span class="s3-tag hum">⚡ ${Number(data.voltage).toFixed(1)}V</span>`);
    }
    if (data.current !== undefined && data.current !== null) {
      tags.push(`<span class="s3-tag">🔌 ${Number(data.current).toFixed(3)}A</span>`);
    }
    if (data.power !== undefined && data.power !== null) {
      tags.push(`<span class="s3-tag temp">💡 ${Number(data.power).toFixed(1)}W</span>`);
    }
    if (data.energy !== undefined && data.energy !== null) {
      tags.push(`<span class="s3-tag">🔋 ${Number(data.energy).toFixed(3)}kWh</span>`);
    }
    if (data.frequency !== undefined && data.frequency !== null) {
      tags.push(`<span class="s3-tag">〰️ ${Number(data.frequency).toFixed(1)}Hz</span>`);
    }
    if (data.pf !== undefined && data.pf !== null) {
      tags.push(`<span class="s3-tag">PF ${Number(data.pf).toFixed(2)}</span>`);
    }
    ['relay1', 'relay2', 'relay3', 'relay4'].forEach((k, idx) => {
      if (data[k] !== undefined) {
        const on = !!data[k];
        tags.push(`<span class="s3-tag ${on ? 'on' : ''}">K${idx + 1}:${on ? 'ON' : 'OFF'}</span>`);
      }
    });
    if (data.led !== undefined) {
      tags.push(`<span class="s3-tag ${data.led ? 'on' : ''}">LED:${data.led ? 'ON' : 'OFF'}</span>`);
    }
    if (!tags.length) {
      tags.push(`<span class="s3-tag">${escapeHtml(JSON.stringify(data))}</span>`);
    }
    return `<div class="s3-payload-tags">${tags.join('')}</div>`;
  }

  function renderRecentRecordsTable() {
    if (!el.s3RecentTbody) return;
    const devFilter = el.s3RecentDevFilter ? el.s3RecentDevFilter.value : 'all';
    const sortDir = el.s3RecentSort ? el.s3RecentSort.value : 'desc';

    let list = s3RecentCache.filter((r) => devFilter === 'all' || r.dev === devFilter);
    list = [...list].sort((a, b) => {
      const ta = (a.ts || 0) * 1000 + (a.seq || 0);
      const tb = (b.ts || 0) * 1000 + (b.seq || 0);
      return sortDir === 'asc' ? ta - tb : tb - ta;
    });

    if (el.s3RecentCount) {
      el.s3RecentCount.textContent = `${list.length} รายการ`;
    }

    if (!list.length) {
      el.s3RecentTbody.innerHTML = '<tr><td colspan="4" class="s3-empty-cell">ยังไม่มีข้อมูลใน ESP32-S3 (ลองกดสวิตช์รีเลย์ หรือกดปุ่ม "บันทึกลง S3 ทันที")</td></tr>';
      return;
    }

    el.s3RecentTbody.innerHTML = list.map((rec) => `
      <tr>
        <td><code>#${Number(rec.seq || 0)}</code></td>
        <td>${escapeHtml(formatS3RecordTime(rec))}</td>
        <td><span class="s3-dev-badge">${escapeHtml(rec.dev || 'unknown')}</span></td>
        <td>${formatS3PayloadTags(rec.data || rec.data_raw)}</td>
      </tr>
    `).join('');
  }

  async function loadMonthlyAnalytics() {
    const filename = el.s3MonthlyFilename ? el.s3MonthlyFilename.value.trim() : '';
    if (!filename) {
      alert('กรุณาระบุชื่อไฟล์รายเดือน เช่น 2026-11.ndjson');
      return;
    }

    if (el.btnS3LoadMonthly) {
      el.btnS3LoadMonthly.disabled = true;
      el.btnS3LoadMonthly.textContent = 'กำลังโหลด...';
    }

    try {
      const rows = await getMonthlyData(filename);
      s3MonthlyCache = rows;
      populateDeviceFilter(el.s3MonthlyDevFilter, s3MonthlyCache);
      renderMonthlyView();
      log(`📈 โหลดข้อมูลรายเดือน ${filename} สำเร็จ (${rows.length} รายการ)`, 'success');
    } catch (err) {
      s3MonthlyCache = [];
      renderMonthlyView(`ไม่พบไฟล์หรือดึงข้อมูลไม่สำเร็จ (${filename}): ${err.message}`);
      log(`โหลดไฟล์ ${filename} ไม่สำเร็จ: ${err.message}`, 'warn');
    } finally {
      if (el.btnS3LoadMonthly) {
        el.btnS3LoadMonthly.disabled = false;
        el.btnS3LoadMonthly.textContent = '📥 โหลดข้อมูลเดือนนี้';
      }
    }
  }

  function renderMonthlyView(emptyOverrideMsg = '') {
    const devFilter = el.s3MonthlyDevFilter ? el.s3MonthlyDevFilter.value : 'all';
    const filtered = s3MonthlyCache.filter((r) => devFilter === 'all' || r.dev === devFilter);

    // เรียงจากเก่าไปใหม่สำหรับวาดกราฟเส้น
    const chronological = [...filtered].sort((a, b) => ((a.ts || 0) - (b.ts || 0)) || ((a.seq || 0) - (b.seq || 0)));

    const voltages = [];
    const powers = [];
    let maxEnergy = 0;

    chronological.forEach((r) => {
      const d = r.data || {};
      const v = Number(d.voltage);
      const p = Number(d.power);
      const e = Number(d.energy);
      if (!Number.isNaN(v) && v > 0) voltages.push(v);
      if (!Number.isNaN(p) && p >= 0 && d.power !== undefined) powers.push(p);
      if (!Number.isNaN(e) && e > maxEnergy) maxEnergy = e;
    });

    if (el.s3KpiCount) el.s3KpiCount.textContent = `${filtered.length.toLocaleString()} รายการ`;
    if (el.s3KpiDevs) el.s3KpiDevs.textContent = `${maxEnergy.toFixed(3)} kWh`;

    if (el.s3KpiTemp) {
      if (voltages.length) {
        const avgV = voltages.reduce((a, b) => a + b, 0) / voltages.length;
        const maxV = Math.max(...voltages);
        el.s3KpiTemp.textContent = `${avgV.toFixed(1)} / ${maxV.toFixed(1)} V`;
      } else {
        el.s3KpiTemp.textContent = '-- / -- V';
      }
    }

    if (el.s3KpiHum) {
      if (powers.length) {
        const avgP = powers.reduce((a, b) => a + b, 0) / powers.length;
        const maxP = Math.max(...powers);
        el.s3KpiHum.textContent = `${avgP.toFixed(1)} / ${maxP.toFixed(1)} W`;
      } else {
        el.s3KpiHum.textContent = '-- / -- W';
      }
    }

    renderMonthlyTrendSvg(chronological);

    if (el.s3MonthlyTbody) {
      const latestFirst = [...chronological].reverse().slice(0, 100);
      if (!latestFirst.length) {
        el.s3MonthlyTbody.innerHTML = `<tr><td colspan="4" class="s3-empty-cell">${escapeHtml(emptyOverrideMsg || 'ไม่มีข้อมูลในตัวกรองที่เลือก')}</td></tr>`;
      } else {
        el.s3MonthlyTbody.innerHTML = latestFirst.map((rec) => `
          <tr>
            <td><code>#${Number(rec.seq || 0)}</code></td>
            <td>${escapeHtml(formatS3RecordTime(rec))}</td>
            <td><span class="s3-dev-badge">${escapeHtml(rec.dev || 'unknown')}</span></td>
            <td>${formatS3PayloadTags(rec.data || rec.data_raw)}</td>
          </tr>
        `).join('');
      }
    }
  }

  function renderMonthlyTrendSvg(records) {
    if (!el.s3TrendSvg || !el.s3ChartEmpty) return;

    const points = records
      .map((r) => {
        const d = r.data || {};
        const p = d.power !== undefined ? Number(d.power) : null;
        const v = d.voltage !== undefined ? Number(d.voltage) : null;
        return {
          power: p !== null && !Number.isNaN(p) ? p : null,
          voltage: v !== null && !Number.isNaN(v) && v > 0 ? v : null
        };
      })
      .filter((p) => p.power !== null || p.voltage !== null);

    if (points.length < 2) {
      el.s3TrendSvg.style.display = 'none';
      el.s3ChartEmpty.style.display = 'block';
      el.s3ChartEmpty.textContent = points.length === 1
        ? 'พบข้อมูล PZEM 1 จุด (ต้องการอย่างน้อย 2 จุดเพื่อวาดกราฟแนวโน้ม)'
        : 'ยังไม่มีจุดข้อมูลกำลังไฟฟ้า/แรงดันไฟฟ้าจาก PZEM สำหรับการวาดกราฟในไฟล์นี้';
      return;
    }

    el.s3ChartEmpty.style.display = 'none';
    el.s3TrendSvg.style.display = 'block';

    // Downsample หากมีข้อมูลหลายพันจุดเพื่อความลื่นไหล
    const maxPts = 120;
    const step = Math.max(1, Math.ceil(points.length / maxPts));
    const sampled = points.filter((_, idx) => idx % step === 0 || idx === points.length - 1);

    const maxPowerScale = Math.max(500, ...sampled.map((s) => s.power || 0));

    const W = 800;
    const H = 220;
    const padX = 36;
    const padY = 20;
    const plotW = W - padX * 2;
    const plotH = H - padY * 2;

    const mapX = (i) => padX + (i / Math.max(1, sampled.length - 1)) * plotW;
    const mapY = (val, minV, maxV) => {
      const clamped = Math.min(Math.max(val, minV), maxV);
      return padY + plotH - ((clamped - minV) / Math.max(1, maxV - minV)) * plotH;
    };

    const powerPath = [];
    const voltPath = [];
    sampled.forEach((pt, idx) => {
      const x = mapX(idx).toFixed(1);
      if (pt.power !== null) {
        const yP = mapY(pt.power, 0, maxPowerScale).toFixed(1);
        powerPath.push(`${powerPath.length === 0 ? 'M' : 'L'}${x},${yP}`);
      }
      if (pt.voltage !== null) {
        const yV = mapY(pt.voltage, 180, 260).toFixed(1);
        voltPath.push(`${voltPath.length === 0 ? 'M' : 'L'}${x},${yV}`);
      }
    });

    const gridLines = [0.25, 0.5, 0.75].map((ratio) => {
      const y = (padY + plotH * ratio).toFixed(1);
      return `<line x1="${padX}" y1="${y}" x2="${W - padX}" y2="${y}" stroke="rgba(255,255,255,0.07)" stroke-dasharray="4 4"/>`;
    }).join('');

    el.s3TrendSvg.innerHTML = `
      ${gridLines}
      ${voltPath.length > 1 ? `<path d="${voltPath.join(' ')}" fill="none" stroke="#38bdf8" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>` : ''}
      ${powerPath.length > 1 ? `<path d="${powerPath.join(' ')}" fill="none" stroke="#f59e0b" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"/>` : ''}
    `;
  }

  async function exportMonthlyCsv() {
    const filename = el.s3MonthlyFilename ? el.s3MonthlyFilename.value.trim() : 'data.ndjson';
    let rows = s3MonthlyCache;
    if (!rows.length) {
      try {
        rows = await getMonthlyData(filename);
        s3MonthlyCache = rows;
        renderMonthlyView();
      } catch (err) {
        alert(`ไม่สามารถดึงไฟล์ ${filename} เพื่อส่งออก CSV ได้:\n${err.message}`);
        return;
      }
    }
    if (!rows.length) {
      alert('ไม่มีข้อมูลสำหรับส่งออก CSV');
      return;
    }

    const keys = Array.from(new Set(rows.flatMap((r) => Object.keys(r.data || {}))));
    const escCsv = (v) => `"${String(v ?? '').replace(/"/g, '""')}"`;
    const header = ['ts', 'iso_time', 'dev', 'seq', ...keys].join(',');
    const lines = rows.map((r) => {
      const iso = r.ts ? new Date(r.ts * 1000).toISOString() : '';
      return [r.ts, iso, r.dev, r.seq, ...keys.map((k) => (r.data || {})[k])].map(escCsv).join(',');
    });

    const blob = new Blob(['\uFEFF' + header + '\n' + lines.join('\n')], { type: 'text/csv;charset=utf-8;' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = filename.replace(/\.ndjson$/i, '') + '.csv';
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1500);
  }

  async function testS3ConnectionModal() {
    const testUrl = (el.cfgS3Url ? el.cfgS3Url.value.trim() : SERVER).replace(/\/+$/, '');
    const testKey = el.cfgS3Key ? el.cfgS3Key.value.trim() : API_KEY;
    if (!testUrl) {
      alert('กรุณากรอก ESP32-S3 Server URL');
      return;
    }

    el.btnTestS3.disabled = true;
    el.btnTestS3.innerHTML = '<span>กำลังตรวจ...</span>';
    try {
      const [hRes, rRes] = await Promise.all([
        fetchWithTimeout(`${testUrl}/api/v1/health`, {}, 4000),
        fetchWithTimeout(`${testUrl}/api/v1/recent?limit=1`, { headers: { 'X-API-Key': testKey } }, 4000)
      ]);
      if (rRes.status === 401) {
        alert('ติดต่อ ESP32-S3 ได้ แต่ API Key ไม่ถูกต้อง (401 Unauthorized)');
      } else if (hRes.ok && rRes.ok) {
        const h = await hRes.json();
        alert(`เชื่อมต่อ ESP32-S3 Data Server สำเร็จ!\nเฟิร์มแวร์: ${h.fw} v${h.ver}\nIP: ${h.ip} (${h.rssi} dBm)\nบันทึกแล้ว: ${h.written} รายการ`);
      } else {
        alert(`เชื่อมต่อไม่สมบูรณ์: Health=${hRes.status}, Auth=${rRes.status}`);
      }
    } catch (err) {
      alert(`ไม่สามารถเชื่อมต่อ ${testUrl} ได้:\n${err.message}`);
    } finally {
      el.btnTestS3.disabled = false;
      el.btnTestS3.innerHTML = '<span>ทดสอบ S3 Server</span>';
    }
  }

  function bindS3Events() {
    // Primary View Switcher: Dashboard <-> History Log
    if (el.navTabDashboard && el.navTabHistory && el.viewDashboard && el.viewHistory) {
      el.navTabDashboard.addEventListener('click', () => {
        el.navTabDashboard.classList.add('active');
        el.navTabHistory.classList.remove('active');
        el.viewDashboard.classList.add('active');
        el.viewHistory.classList.remove('active');
      });

      el.navTabHistory.addEventListener('click', () => {
        el.navTabHistory.classList.add('active');
        el.navTabDashboard.classList.remove('active');
        el.viewHistory.classList.add('active');
        el.viewDashboard.classList.remove('active');
        refreshS3All(false);
      });
    }

    if (el.tabBtnS3Recent && el.tabBtnS3Monthly) {
      el.tabBtnS3Recent.addEventListener('click', () => {
        el.tabBtnS3Recent.classList.add('active');
        el.tabBtnS3Monthly.classList.remove('active');
        if (el.s3PanelRecent) el.s3PanelRecent.classList.add('active');
        if (el.s3PanelMonthly) el.s3PanelMonthly.classList.remove('active');
      });

      el.tabBtnS3Monthly.addEventListener('click', () => {
        el.tabBtnS3Monthly.classList.add('active');
        el.tabBtnS3Recent.classList.remove('active');
        if (el.s3PanelMonthly) el.s3PanelMonthly.classList.add('active');
        if (el.s3PanelRecent) el.s3PanelRecent.classList.remove('active');
        if (s3MonthlyCache.length === 0 && el.s3MonthlyFilename && el.s3MonthlyFilename.value.trim()) {
          loadMonthlyAnalytics();
        }
      });
    }

    if (el.chkS3AutoLog) {
      el.chkS3AutoLog.addEventListener('change', () => {
        config.s3AutoLog = el.chkS3AutoLog.checked;
        localStorage.setItem(STORAGE_KEY, JSON.stringify(config));
        log(config.s3AutoLog ? 'เปิดการบันทึกข้อมูลอัตโนมัติลง ESP32-S3' : 'ปิดการบันทึกข้อมูลอัตโนมัติลง ESP32-S3', 'normal');
      });
    }

    if (el.btnS3SaveNow) {
      el.btnS3SaveNow.addEventListener('click', saveCurrentSnapshotToS3);
    }

    if (el.btnS3Refresh) {
      el.btnS3Refresh.addEventListener('click', () => refreshS3All(false));
    }

    if (el.s3RecentDevFilter) {
      el.s3RecentDevFilter.addEventListener('change', renderRecentRecordsTable);
    }

    if (el.s3RecentSort) {
      el.s3RecentSort.addEventListener('change', renderRecentRecordsTable);
    }

    if (el.s3RecentLimit) {
      el.s3RecentLimit.addEventListener('change', () => refreshS3All(false));
    }

    if (el.s3MonthlyFileSelect) {
      el.s3MonthlyFileSelect.addEventListener('change', () => {
        if (el.s3MonthlyFileSelect.value && el.s3MonthlyFilename) {
          el.s3MonthlyFilename.value = el.s3MonthlyFileSelect.value;
          loadMonthlyAnalytics();
        }
      });
    }

    if (el.btnS3LoadMonthly) {
      el.btnS3LoadMonthly.addEventListener('click', loadMonthlyAnalytics);
    }

    if (el.s3MonthlyDevFilter) {
      el.s3MonthlyDevFilter.addEventListener('change', () => renderMonthlyView());
    }

    if (el.btnS3ExportCsv) {
      el.btnS3ExportCsv.addEventListener('click', exportMonthlyCsv);
    }
  }

  function escapeHtml(str) {
    return String(str ?? '').replace(/[&<>"']/g, (c) => ({
      '&': '&amp;',
      '<': '&lt;',
      '>': '&gt;',
      '"': '&quot;',
      "'": '&#39;'
    }[c]));
  }

  // Start app
  init();

})();
