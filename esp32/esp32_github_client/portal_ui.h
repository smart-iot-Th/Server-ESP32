#ifndef PORTAL_UI_H
#define PORTAL_UI_H

#include <pgmspace.h>

// =============================================================================
// 1. หน้าตั้งค่าเริ่มต้น (Config Mode: เลือก Online / Offline + สแกน Wi-Fi)
// =============================================================================
const char PORTAL_CONFIG_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="th">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Smart Power IoT - Config Mode</title>
<style>
  :root{--bg:#060c18;--card:#0f172a;--card2:#162238;--border:rgba(148,163,184,.18);--text:#f1f5f9;--muted:#94a3b8;--accent:#38bdf8;--green:#10b981;--warn:#f59e0b;--red:#ef4444}
  *{box-sizing:border-box;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
  body{margin:0;padding:16px;background:radial-gradient(circle at top,#0e223d 0%,var(--bg) 65%);color:var(--text);min-height:100vh}
  .wrap{max-width:460px;margin:0 auto}
  .hero{text-align:center;padding:14px 10px 18px}
  .logo{display:inline-flex;align-items:center;justify-content:center;width:54px;height:54px;border-radius:16px;background:linear-gradient(135deg,#0284c7,#10b981);font-size:28px;box-shadow:0 8px 24px rgba(56,189,248,.28);margin-bottom:10px}
  h1{margin:0;font-size:1.3rem;font-weight:700}
  .sub{margin:4px 0 0;font-size:.84rem;color:var(--muted)}
  .mode-tabs{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-bottom:14px}
  .tab-btn{border:1px solid var(--border);background:var(--card);color:var(--muted);padding:12px 10px;border-radius:14px;cursor:pointer;text-align:center;transition:.2s;font-weight:600;font-size:.88rem}
  .tab-btn span{display:block;font-size:1.3rem;margin-bottom:4px}
  .tab-btn.active{background:linear-gradient(135deg,rgba(56,189,248,.18),rgba(16,185,129,.12));border-color:var(--accent);color:#fff;box-shadow:0 4px 18px rgba(56,189,248,.18)}
  .card{background:rgba(15,23,42,.92);border:1px solid var(--border);border-radius:18px;padding:16px;box-shadow:0 12px 30px rgba(0,0,0,.35)}
  .row-head{display:flex;justify-content:space-between;align-items:center;margin-bottom:10px}
  .row-head h2{margin:0;font-size:.98rem}
  .btn-sm{background:var(--card2);border:1px solid var(--border);color:var(--accent);padding:6px 12px;border-radius:99px;font-size:.78rem;cursor:pointer;font-weight:600}
  .wifi-list{max-height:245px;overflow-y:auto;display:flex;flex-direction:column;gap:8px;margin-bottom:14px}
  .wifi-item{display:flex;align-items:center;justify-content:space-between;padding:10px 12px;border-radius:12px;background:var(--card2);border:1px solid transparent;cursor:pointer;transition:.15s}
  .wifi-item:hover,.wifi-item.sel{border-color:var(--accent);background:rgba(56,189,248,.13)}
  .w-left{min-width:0;flex:1}
  .w-ssid{font-weight:600;font-size:.9rem;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
  .w-meta{font-size:.74rem;color:var(--muted);margin-top:2px;display:flex;align-items:center;gap:6px;flex-wrap:wrap}
  .badge{padding:2px 7px;border-radius:99px;font-size:.68rem;font-weight:700}
  .b-best{background:rgba(16,185,129,.2);color:#34d399}
  .b-good{background:rgba(245,158,11,.2);color:#fbbf24}
  .b-weak{background:rgba(239,68,68,.2);color:#f87171}
  .w-right{text-align:right;margin-left:8px;font-size:.78rem;color:var(--muted);white-space:nowrap}
  label{display:block;font-size:.8rem;color:var(--muted);margin:10px 0 5px}
  .inp-wrap{position:relative}
  input{width:100%;padding:11px 12px;border-radius:11px;border:1px solid var(--border);background:#091120;color:#fff;font-size:.92rem;outline:none}
  input:focus{border-color:var(--accent)}
  .eye{position:absolute;right:10px;top:50%;transform:translateY(-50%);background:none;border:none;color:var(--muted);cursor:pointer;font-size:1rem}
  .btn-main{width:100%;margin-top:14px;padding:13px;border:none;border-radius:13px;background:linear-gradient(135deg,#0284c7,#10b981);color:#fff;font-size:.96rem;font-weight:700;cursor:pointer;box-shadow:0 8px 20px rgba(16,185,129,.25)}
  .btn-main:disabled{opacity:.55;cursor:not-allowed}
  .btn-off{background:linear-gradient(135deg,#475569,#1e293b);border:1px solid var(--border);box-shadow:none}
  .alert{margin-top:12px;padding:11px 13px;border-radius:12px;font-size:.84rem;line-height:1.5;display:none}
  .alert.err{display:block;background:rgba(239,68,68,.15);border:1px solid rgba(239,68,68,.4);color:#fecaca}
  .alert.ok{display:block;background:rgba(16,185,129,.15);border:1px solid rgba(16,185,129,.45);color:#bbf7d0}
  .alert.info{display:block;background:rgba(56,189,248,.14);border:1px solid rgba(56,189,248,.4);color:#bae6fd}
  .hidden{display:none}
  .foot{margin-top:14px;text-align:center;font-size:.75rem;color:var(--muted);line-height:1.55;padding:10px;border-radius:12px;background:rgba(15,23,42,.55);border:1px dashed var(--border)}
  .link-btn{display:inline-block;margin-top:10px;padding:10px 16px;border-radius:10px;background:#10b981;color:#fff;text-decoration:none;font-weight:700;font-size:.88rem}
</style>
</head>
<body>
<div class="wrap">
  <div class="hero">
    <div class="logo">⚡</div>
    <h1>Smart Power IoT — Config Mode</h1>
    <p class="sub">เลือกรูปแบบการทำงานเริ่มต้นของบอร์ด ESP32</p>
  </div>

  <div class="mode-tabs">
    <button type="button" class="tab-btn active" id="tabOnline" onclick="setTab('online')">
      <span>🌐</span>Online Mode<br><small style="font-weight:400;opacity:.8">เชื่อม Wi-Fi + Web App</small>
    </button>
    <button type="button" class="tab-btn" id="tabOffline" onclick="setTab('offline')">
      <span>📡</span>Offline Mode<br><small style="font-weight:400;opacity:.8">ไม่ต่อเน็ต คุมผ่านบอร์ด</small>
    </button>
  </div>

  <!-- PANEL: ONLINE -->
  <div class="card" id="panelOnline">
    <div class="row-head">
      <h2>📶 เลือก Wi-Fi (เรียงตามความเสถียร)</h2>
      <button type="button" class="btn-sm" id="btnScan" onclick="scanWifi()">🔄 สแกนใหม่</button>
    </div>
    <div class="wifi-list" id="wifiList">
      <div style="text-align:center;padding:24px;color:var(--muted);font-size:.86rem">⏳ กำลังค้นหาสัญญาณ Wi-Fi รอบตัว...</div>
    </div>

    <label for="ssidInput">ชื่อ Wi-Fi (SSID)</label>
    <input id="ssidInput" type="text" placeholder="แตะเลือกด้านบน หรือพิมพ์ชื่อ Wi-Fi" autocomplete="off">

    <label for="passInput">รหัสผ่าน Wi-Fi</label>
    <div class="inp-wrap">
      <input id="passInput" type="password" placeholder="ใส่รหัสผ่าน (ปล่อยว่างถ้าไม่มีรหัส)">
      <button type="button" class="eye" onclick="togglePass()">👁️</button>
    </div>

    <button type="button" class="btn-main" id="btnConnect" onclick="connectOnline()">🔗 เชื่อมต่อและเริ่มทำงาน</button>
    <div id="onlineAlert" class="alert"></div>
  </div>

  <!-- PANEL: OFFLINE -->
  <div class="card hidden" id="panelOffline">
    <h2 style="margin:0 0 8px;font-size:1rem">📡 ใช้งานโหมด Offline (Standalone)</h2>
    <p style="margin:0 0 12px;font-size:.85rem;color:var(--muted);line-height:1.6">
      บอร์ดจะปล่อยสัญญาณ Wi-Fi ชื่อ <strong style="color:#fff">SmartPower-Offline</strong> และเปิดหน้าเว็บควบคุมในตัวบอร์ดที่ <strong style="color:var(--accent)">http://192.168.4.1</strong><br>
      • ดูค่าไฟฟ้าครบ 6 ค่า (V, A, W, kWh, Hz, PF) แบบเรียลไทม์<br>
      • เปิด-ปิด Relay 1–4 ได้ทันทีโดยไม่ต้องใช้อินเทอร์เน็ต
    </p>
    <button type="button" class="btn-main btn-off" id="btnOffline" onclick="enableOffline()">📡 เปิดใช้งานโหมด Offline ทันที</button>
    <div id="offlineAlert" class="alert"></div>
  </div>

  <div class="foot">
    💡 <strong>วิธีรีเซ็ตกลับมาหน้า Config ภายหลัง:</strong><br>
    กดปุ่ม <strong>BOOT</strong> ค้างไว้ <strong>5 วินาที</strong> หรือกดปุ่ม <strong>EN ย้ำ 3 ครั้งติดกัน</strong><br>
    (ไฟสีฟ้า <strong>D2</strong> จะกะพริบรัว 10 ครั้ง + ติดค้าง 1 วิ แล้วย้อนกลับมาหน้านี้)
  </div>
</div>

<script>
let selectedSsid = '';
function setTab(m){
  document.getElementById('tabOnline').classList.toggle('active', m==='online');
  document.getElementById('tabOffline').classList.toggle('active', m==='offline');
  document.getElementById('panelOnline').classList.toggle('hidden', m!=='online');
  document.getElementById('panelOffline').classList.toggle('hidden', m!=='offline');
}
function togglePass(){
  const p = document.getElementById('passInput');
  p.type = p.type === 'password' ? 'text' : 'password';
}
function showAlert(id, type, html){
  const el = document.getElementById(id);
  el.className = 'alert ' + type;
  el.innerHTML = html;
}
function esc(s){
  return String(s||'').replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');
}
async function scanWifi(){
  const list = document.getElementById('wifiList');
  const btn = document.getElementById('btnScan');
  btn.disabled = true; btn.textContent = '⏳ กำลังสแกน...';
  list.innerHTML = '<div style="text-align:center;padding:24px;color:var(--muted);font-size:.86rem">🔍 กำลังสแกนหา Wi-Fi ที่เสถียรที่สุด...</div>';
  try{
    const r = await fetch('/api/scan');
    const nets = await r.json();
    if(!Array.isArray(nets) || nets.length === 0){
      list.innerHTML = '<div style="text-align:center;padding:20px;color:var(--muted)">ไม่พบสัญญาณ Wi-Fi กรุณากดสแกนใหม่</div>';
      return;
    }
    list.innerHTML = nets.map((n, idx) => {
      let bClass = 'b-weak', bText = 'สัญญาณอ่อน';
      if(n.rssi >= -62){ bClass = 'b-best'; bText = idx === 0 ? '⭐ เสถียรที่สุด (แนะนำ)' : '🟢 เสถียรดีมาก'; }
      else if(n.rssi >= -75){ bClass = 'b-good'; bText = '🟡 ใช้งานได้ดี'; }
      const q = Math.max(0, Math.min(100, 2 * (n.rssi + 100)));
      const lock = n.open ? '🔓 เปิดโล่ง' : '🔒 มีรหัส';
      const safeSsid = esc(n.ssid);
      return `<div class="wifi-item" onclick="pickWifi(this, '${safeSsid.replace(/'/g,"&#39;")}')">
        <div class="w-left">
          <div class="w-ssid">${safeSsid}</div>
          <div class="w-meta"><span class="badge ${bClass}">${bText}</span><span>${lock}</span></div>
        </div>
        <div class="w-right"><strong>${q}%</strong><br>${n.rssi} dBm</div>
      </div>`;
    }).join('');
  }catch(e){
    list.innerHTML = '<div style="text-align:center;padding:20px;color:#f87171">สแกนไม่สำเร็จ กรุณากดสแกนใหม่</div>';
  }finally{
    btn.disabled = false; btn.textContent = '🔄 สแกนใหม่';
  }
}
function pickWifi(el, ssid){
  document.querySelectorAll('.wifi-item').forEach(i => i.classList.remove('sel'));
  el.classList.add('sel');
  const d = document.createElement('textarea');
  d.innerHTML = ssid;
  selectedSsid = d.value;
  document.getElementById('ssidInput').value = selectedSsid;
  document.getElementById('passInput').focus();
}
async function connectOnline(){
  const ssid = document.getElementById('ssidInput').value.trim();
  const password = document.getElementById('passInput').value;
  if(!ssid){ showAlert('onlineAlert','err','⚠️ กรุณาเลือกหรือกรอกชื่อ Wi-Fi ก่อนครับ'); return; }
  const btn = document.getElementById('btnConnect');
  btn.disabled = true; btn.textContent = '⏳ กำลังทดสอบเชื่อมต่อ Wi-Fi...';
  showAlert('onlineAlert','info','📡 กำลังเชื่อมต่อ <strong>'+esc(ssid)+'</strong> (รอประมาณ 5-10 วินาที)...');
  try{
    const r = await fetch('/api/connect', {
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body: JSON.stringify({ssid, password})
    });
    const res = await r.json();
    if(res.ok){
      showAlert('onlineAlert','ok',
        '✅ <strong>เชื่อมต่อ Wi-Fi สำเร็จ!</strong> (IP: '+esc(res.ip)+')<br>'+
        'หน้า Config นี้จะปิดตัวลงอัตโนมัติใน 4 วินาที เพื่อให้บอร์ดทำงานเข้า Web App ปกติครับ<br>'+
        '<a class="link-btn" href="https://smart-iot-th.github.io/WebApp-IOT.AR/" target="_blank">🚀 เปิด Web App ใช้งานเลย</a>'
      );
      btn.textContent = '✅ เชื่อมต่อสำเร็จแล้ว';
    }else{
      showAlert('onlineAlert','err','❌ เชื่อมต่อไม่สำเร็จ: ' + esc(res.error || 'รหัสผ่านไม่ถูกต้องหรือสัญญาณหลุด') + '<br>กรุณาตรวจสอบรหัสผ่านแล้วลองใหม่ครับ');
      btn.disabled = false; btn.textContent = '🔗 เชื่อมต่อและเริ่มทำงาน';
    }
  }catch(e){
    showAlert('onlineAlert','err','⚠️ ขาดการเชื่อมต่อกับบอร์ดชั่วคราว กรุณาลองกดเชื่อมต่ออีกครั้ง');
    btn.disabled = false; btn.textContent = '🔗 เชื่อมต่อและเริ่มทำงาน';
  }
}
async function enableOffline(){
  if(!confirm('ต้องการสลับไปใช้งานโหมด Offline (ไม่ต่ออินเทอร์เน็ต) ใช่หรือไม่?')) return;
  const btn = document.getElementById('btnOffline');
  btn.disabled = true; btn.textContent = '⏳ กำลังเปิดโหมด Offline...';
  try{
    await fetch('/api/set-offline', {method:'POST'});
    showAlert('offlineAlert','ok',
      '✅ <strong>บันทึกโหมด Offline แล้ว!</strong><br>'+
      'บอร์ดกำลังรีสตาร์ท... กรุณาเชื่อม Wi-Fi ชื่อ <strong>SmartPower-Offline</strong> แล้วเปิดเบราว์เซอร์ไปที่ <strong>http://192.168.4.1</strong>'
    );
  }catch(e){
    showAlert('offlineAlert','err','⚠️ เกิดข้อผิดพลาด กรุณาลองใหม่');
    btn.disabled = false; btn.textContent = '📡 เปิดใช้งานโหมด Offline ทันที';
  }
}
window.onload = scanWifi;
</script>
</body>
</html>)rawliteral";

// =============================================================================
// 2. หน้า Offline Dashboard (ถอดแบบ Web App: ดูค่าไฟฟ้า 6 ค่า + คุม Relay 1-4)
// =============================================================================
const char PORTAL_OFFLINE_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="th">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Smart Power IoT - Offline Mode</title>
<style>
  :root{--bg:#060c18;--card:#0e1729;--card2:#132038;--border:rgba(148,163,184,.16);--text:#f8fafc;--muted:#94a3b8;--cyan:#38bdf8;--green:#10b981;--amber:#f59e0b;--red:#ef4444}
  *{box-sizing:border-box;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
  body{margin:0;padding:14px 14px 32px;background:radial-gradient(circle at top,#0c2240 0%,var(--bg) 60%);color:var(--text);min-height:100vh}
  .wrap{max-width:480px;margin:0 auto}
  .topbar{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:12px}
  .pill{display:inline-flex;align-items:center;gap:6px;padding:6px 11px;border-radius:99px;font-size:.76rem;font-weight:700;background:rgba(16,185,129,.15);border:1px solid rgba(16,185,129,.38);color:#34d399}
  .cfg-btn{background:var(--card2);border:1px solid var(--border);color:var(--text);padding:7px 12px;border-radius:99px;font-size:.76rem;font-weight:600;cursor:pointer}
  .hero-card{background:linear-gradient(155deg,#0f2744 0%,#0b1426 100%);border:1px solid rgba(56,189,248,.28);border-radius:20px;padding:16px;margin-bottom:14px;box-shadow:0 10px 28px rgba(0,0,0,.35)}
  .hero-top{display:flex;justify-content:space-between;align-items:center;font-size:.86rem;color:var(--cyan);font-weight:600}
  .hero-mid{display:flex;justify-content:space-between;align-items:flex-end;margin:10px 0}
  .big-w{font-size:2.35rem;font-weight:800;line-height:1}
  .big-w span{font-size:1rem;font-weight:600;color:var(--cyan);margin-left:4px}
  .cost-box{text-align:right}
  .cost-lbl{font-size:.72rem;color:var(--muted)}
  .cost-val{font-size:1.25rem;font-weight:800;color:var(--green)}
  .bar-bg{height:8px;border-radius:99px;background:rgba(255,255,255,.08);overflow:hidden;margin:8px 0}
  .bar-fill{height:100%;width:0%;background:linear-gradient(90deg,#10b981,#38bdf8,#f59e0b);transition:width .35s}
  .hero-foot{display:flex;justify-content:space-between;font-size:.75rem;color:var(--muted)}
  .sec-title{font-size:.9rem;font-weight:700;margin:14px 2px 8px;color:#e2e8f0;display:flex;justify-content:space-between;align-items:center}
  .grid6{display:grid;grid-template-columns:1fr 1fr;gap:10px}
  .m-card{background:var(--card);border:1px solid var(--border);border-radius:16px;padding:12px 13px}
  .m-head{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px}
  .m-ico{width:28px;height:28px;border-radius:8px;background:rgba(255,255,255,.06);display:inline-flex;align-items:center;justify-content:center;font-size:.95rem}
  .m-tag{font-size:.68rem;font-weight:700;padding:2px 8px;border-radius:99px;background:rgba(16,185,129,.16);color:#34d399}
  .m-lbl{font-size:.76rem;color:var(--muted);margin-bottom:3px}
  .m-val{font-size:1.32rem;font-weight:800}
  .relay-card{background:var(--card);border:1px solid var(--border);border-radius:18px;padding:14px;margin-top:8px}
  .all-btns{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:10px}
  .btn-all{padding:9px;border-radius:11px;border:1px solid var(--border);font-weight:700;font-size:.82rem;cursor:pointer;color:#fff}
  .btn-on{background:rgba(16,185,129,.22);border-color:rgba(16,185,129,.45);color:#6ee7b7}
  .btn-off{background:rgba(239,68,68,.18);border-color:rgba(239,68,68,.4);color:#fca5a5}
  .r-row{display:flex;justify-content:space-between;align-items:center;padding:10px 4px;border-top:1px solid var(--border)}
  .r-row:first-of-type{border-top:none}
  .r-name{font-weight:700;font-size:.92rem}
  .r-sub{font-size:.74rem;color:var(--muted)}
  .sw{position:relative;width:52px;height:30px;flex-shrink:0}
  .sw input{opacity:0;width:0;height:0}
  .slider{position:absolute;inset:0;background:#334155;border-radius:99px;cursor:pointer;transition:.2s}
  .slider:before{content:"";position:absolute;height:24px;width:24px;left:3px;bottom:3px;background:#fff;border-radius:50%;transition:.2s}
  .sw input:checked + .slider{background:#10b981}
  .sw input:checked + .slider:before{transform:translateX(22px)}
  .foot{text-align:center;font-size:.74rem;color:var(--muted);margin-top:14px}
</style>
</head>
<body>
<div class="wrap">
  <div class="topbar">
    <span class="pill">📡 Offline Mode • 192.168.4.1</span>
    <button type="button" class="cfg-btn" onclick="resetToConfig()">⚙️ ตั้งค่า Wi-Fi / สลับโหมด</button>
  </div>

  <div class="hero-card">
    <div class="hero-top">
      <span>⚡ กำลังไฟฟ้าใช้งานจริง</span>
      <span id="liveStatus" style="font-size:.74rem;color:#34d399">● เชื่อมต่อตรง</span>
    </div>
    <div class="hero-mid">
      <div class="big-w"><span id="vPowerBig">0.0</span><span>W</span></div>
      <div class="cost-box">
        <div class="cost-lbl">ประมาณการค่าไฟสะสม</div>
        <div class="cost-val" id="vCost">฿0.00</div>
      </div>
    </div>
    <div class="bar-bg"><div class="bar-fill" id="loadBar"></div></div>
    <div class="hero-foot">
      <span id="loadPct">โหลดใช้งาน: 0% ของพิกัด 2200 W</span>
      <span>อัตรา 10.00 ฿/หน่วย</span>
    </div>
  </div>

  <div class="sec-title">
    <span>ค่าพารามิเตอร์ไฟฟ้า (6 ค่าหลัก)</span>
    <small id="pzemBadge" style="color:var(--muted);font-weight:500">รอสัญญาณ...</small>
  </div>

  <div class="grid6">
    <div class="m-card">
      <div class="m-head"><span class="m-ico">⚡</span><span class="m-tag" id="tagV">ปกติ</span></div>
      <div class="m-lbl">แรงดันไฟฟ้า (Voltage)</div>
      <div class="m-val" id="mV">0.0 V</div>
    </div>
    <div class="m-card">
      <div class="m-head"><span class="m-ico">🔌</span><span class="m-tag" id="tagA">ปกติ</span></div>
      <div class="m-lbl">กระแสไฟฟ้า (Current)</div>
      <div class="m-val" id="mA">0.000 A</div>
    </div>
    <div class="m-card">
      <div class="m-head"><span class="m-ico">💡</span><span class="m-tag">ปกติ</span></div>
      <div class="m-lbl">กำลังไฟฟ้า (Power)</div>
      <div class="m-val" id="mW">0.0 W</div>
    </div>
    <div class="m-card">
      <div class="m-head"><span class="m-ico">🔋</span><span class="m-tag" id="tagCost">฿0.00</span></div>
      <div class="m-lbl">พลังงานสะสม (Energy)</div>
      <div class="m-val" id="mE">0.000 kWh</div>
    </div>
    <div class="m-card">
      <div class="m-head"><span class="m-ico">〰️</span><span class="m-tag">เสถียร</span></div>
      <div class="m-lbl">ความถี่ (Frequency)</div>
      <div class="m-val" id="mF">0.0 Hz</div>
    </div>
    <div class="m-card">
      <div class="m-head"><span class="m-ico">🎯</span><span class="m-tag">ดีมาก</span></div>
      <div class="m-lbl">ตัวประกอบกำลัง (PF)</div>
      <div class="m-val" id="mPf">0.00</div>
    </div>
  </div>

  <div class="sec-title"><span>🔌 แผงควบคุมสวิตช์โหลด (Relay 1–4)</span></div>
  <div class="relay-card">
    <div class="all-btns">
      <button type="button" class="btn-all btn-on" onclick="setAllRelays(true)">⚡ เปิดทั้งหมด</button>
      <button type="button" class="btn-all btn-off" onclick="setAllRelays(false)">⏹️ ปิดทั้งหมด</button>
    </div>
    <div class="r-row">
      <div><div class="r-name">⚡ Relay 1</div><div class="r-sub">โหลดหลักช่องที่ 1 (GPIO 4)</div></div>
      <label class="sw"><input type="checkbox" id="sw1" onchange="toggleRelay(1,this.checked)"><span class="slider"></span></label>
    </div>
    <div class="r-row">
      <div><div class="r-name">🔌 Relay 2</div><div class="r-sub">โหลดรองช่องที่ 2 (GPIO 5)</div></div>
      <label class="sw"><input type="checkbox" id="sw2" onchange="toggleRelay(2,this.checked)"><span class="slider"></span></label>
    </div>
    <div class="r-row">
      <div><div class="r-name">💡 Relay 3</div><div class="r-sub">แสงสว่างช่องที่ 3 (GPIO 16)</div></div>
      <label class="sw"><input type="checkbox" id="sw3" onchange="toggleRelay(3,this.checked)"><span class="slider"></span></label>
    </div>
    <div class="r-row">
      <div><div class="r-name">🔋 Relay 4</div><div class="r-sub">โหลดสำรองช่องที่ 4 (GPIO 17)</div></div>
      <label class="sw"><input type="checkbox" id="sw4" onchange="toggleRelay(4,this.checked)"><span class="slider"></span></label>
    </div>
  </div>

  <div class="foot">
    💡 รีเซ็ตกลับหน้าเลือกโหมด: กด <strong>BOOT</strong> ค้าง 5 วิ หรือกด <strong>EN ย้ำ 3 ครั้ง</strong>
  </div>
</div>

<script>
let busy = false;
async function fetchLive(){
  if(busy) return;
  try{
    const r = await fetch('/api/live',{cache:'no-store'});
    const d = await r.json();
    const w = Number(d.w||0), v = Number(d.v||0), a = Number(d.a||0), e = Number(d.e||0), f = Number(d.f||0), pf = Number(d.pf||0);
    const cost = (e * 10).toFixed(2);
    const pct = Math.min(100, Math.round((w / 2200) * 100));
    document.getElementById('vPowerBig').textContent = w.toFixed(1);
    document.getElementById('vCost').textContent = '฿' + cost;
    document.getElementById('loadBar').style.width = pct + '%';
    document.getElementById('loadPct').textContent = 'โหลดใช้งาน: ' + pct + '% ของพิกัด 2200 W';
    document.getElementById('mV').textContent = v.toFixed(1) + ' V';
    document.getElementById('mA').textContent = a.toFixed(3) + ' A';
    document.getElementById('mW').textContent = w.toFixed(1) + ' W';
    document.getElementById('mE').textContent = e.toFixed(3) + ' kWh';
    document.getElementById('tagCost').textContent = '฿' + cost;
    document.getElementById('mF').textContent = f.toFixed(1) + ' Hz';
    document.getElementById('mPf').textContent = pf.toFixed(2);
    document.getElementById('pzemBadge').textContent = d.valid ? '🟢 PZEM พร้อมใช้งาน' : '🟡 รอข้อมูลเซนเซอร์';
    document.getElementById('liveStatus').textContent = '● ออนไลน์ (Offline Hub)';
    document.getElementById('liveStatus').style.color = '#34d399';
    document.getElementById('sw1').checked = !!d.r1;
    document.getElementById('sw2').checked = !!d.r2;
    document.getElementById('sw3').checked = !!d.r3;
    document.getElementById('sw4').checked = !!d.r4;
  }catch(e){
    document.getElementById('liveStatus').textContent = '● ขาดการเชื่อมต่อ';
    document.getElementById('liveStatus').style.color = '#f87171';
  }
}
async function toggleRelay(ch, state){
  busy = true;
  try{
    await fetch('/api/relay', {
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body: JSON.stringify({ch, state})
    });
  }finally{ busy = false; setTimeout(fetchLive, 150); }
}
async function setAllRelays(state){
  busy = true;
  try{
    await fetch('/api/relay', {
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body: JSON.stringify({all: state})
    });
  }finally{ busy = false; setTimeout(fetchLive, 150); }
}
async function resetToConfig(){
  if(!confirm('ต้องการรีเซ็ตกลับไปหน้า Config Mode เพื่อเลือก Wi-Fi ใหม่ใช่หรือไม่?')) return;
  await fetch('/api/reset-mode', {method:'POST'});
  alert('กำลังรีบูตเข้าสู่ Config Mode...\nกรุณาเชื่อมต่อ Wi-Fi ชื่อ SmartPower-Setup ครับ');
}
fetchLive();
setInterval(fetchLive, 1500);
</script>
</body>
</html>)rawliteral";

#endif // PORTAL_UI_H
