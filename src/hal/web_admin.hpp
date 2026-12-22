#pragma once
// หน้าเว็บจัดการ (ต้อง login) + API: นาฬิกาปลุก, เสียง, ตั้งค่า, อัปโหลด
#include <Arduino.h>
#include <WiFi.h>
#include "esp_task_wdt.h"
#include "app_config.h"
#include "hal/storage.hpp"
#include "hal/log.hpp"
#include "hal/web.hpp"
#include "hal/alarms.hpp"
#include "hal/audio_cmd.hpp"
#include "hal/backlight.hpp"

#define UPLOAD_MAX_BYTES (10UL * 1024UL * 1024UL)

// ---------- auth (HTTP Basic, user "admin") ----------
inline uint8_t g_authFails = 0;
inline uint32_t g_authLockUntil = 0;

inline bool webAuthCheck(bool respond) {
  if (g_secrets.web_pass.length() == 0) {
    if (respond) g_web.send(403, "text/plain",
      "Admin password not set. Add \"web_pass\" to /config/secrets.json or run Lumo-Setup again.");
    return false;
  }
  if (g_authLockUntil && (int32_t)(g_authLockUntil - millis()) > 0) {
    if (respond) g_web.send(429, "text/plain", "Too many failed attempts. Try again in a minute.");
    return false;
  }
  if (g_web.authenticate("admin", g_secrets.web_pass.c_str())) { g_authFails = 0; return true; }
  if (g_web.hasHeader("Authorization")) {
    if (++g_authFails >= 5) { g_authLockUntil = millis() + 60000; g_authFails = 0; logI("WEB", "auth lockout 60 s"); }
  }
  if (respond) g_web.requestAuthentication(BASIC_AUTH, "Lumo");
  return false;
}
inline bool webAuth() { return webAuthCheck(true); }

inline void sendJson(int code, const JsonDocument& d) {
  String js; serializeJson(d, js);
  g_web.sendHeader("Cache-Control", "no-store");
  g_web.send(code, "application/json", js);
}
inline void sendErr(int code, const char* msg) {
  JsonDocument d; d["ok"] = false; d["error"] = msg;
  sendJson(code, d);
}
inline void sendOk() { JsonDocument d; d["ok"] = true; sendJson(200, d); }

// ---------- alarms ----------
inline void apiAlarmsGet() {
  if (!webAuth()) return;
  JsonDocument d; d["ok"] = true;
  JsonArray arr = d["alarms"].to<JsonArray>();
  if (alarmsLock()) {
    for (const Alarm& a : g_alarms) alarmToJson(a, arr.add<JsonObject>());
    alarmsUnlock();
  }
  sendJson(200, d);
}

inline void apiAlarmsPost() {
  if (!webAuth()) return;
  JsonDocument d;
  if (deserializeJson(d, g_web.arg("plain"))) { sendErr(400, "Invalid JSON"); return; }
  Alarm a; String err;
  if (!alarmParse(d.as<JsonObjectConst>(), a, err)) { sendErr(400, err.c_str()); return; }
  uint32_t id = d["id"] | 0;
  if (!alarmsLock()) { sendErr(503, "Busy, try again"); return; }
  bool ok = false; uint32_t outId = 0;
  if (id == 0) {
    if (g_alarms.size() >= MAX_ALARMS) err = "Too many alarms (max 32)";
    else { a.id = g_alarmNextId++; g_alarms.push_back(a); outId = a.id; ok = true; }
  } else {
    for (Alarm& x : g_alarms) if (x.id == id) { a.id = id; x = a; ok = true; outId = id; break; }
    if (!ok) err = "Alarm not found";
  }
  bool saved = ok ? alarmsSaveLocked() : false;
  alarmsUnlock();
  if (!ok) { sendErr(400, err.c_str()); return; }
  logI("ALARM", "%s id=%u %02u:%02u days=0x%02X en=%d sound='%s'", id ? "updated" : "added",
       (unsigned)outId, a.hour, a.minute, a.days, (int)a.enabled, a.sound.c_str());
  JsonDocument r; r["ok"] = true; r["id"] = outId;
  if (!saved) r["warning"] = g_sdOk ? "Could not write alarms.json" : "SD card not available - alarm will be lost on reboot";
  sendJson(200, r);
}

inline void apiAlarmsDelete() {
  if (!webAuth()) return;
  uint32_t id = (uint32_t)g_web.arg("id").toInt();
  if (!alarmsLock()) { sendErr(503, "Busy, try again"); return; }
  bool found = false;
  for (size_t i = 0; i < g_alarms.size(); i++) if (g_alarms[i].id == id) { g_alarms.erase(g_alarms.begin() + i); found = true; break; }
  if (found) alarmsSaveLocked();
  alarmsUnlock();
  if (!found) { sendErr(404, "Alarm not found"); return; }
  logI("ALARM", "deleted id=%u", (unsigned)id);
  sendOk();
}

// ---------- sounds ----------
inline void apiSoundsGet() {
  if (!webAuth()) return;
  JsonDocument d; d["ok"] = true; d["sd"] = g_sdOk;
  JsonArray arr = d["sounds"].to<JsonArray>();
  if (g_sdOk && sdLock()) {
    File dir = SD_MMC.open(DIR_ALARM);
    if (dir && dir.isDirectory()) {
      File f = dir.openNextFile();
      int n = 0;
      while (f && n < 100) {
        if (!f.isDirectory()) {
          String nm = f.name();
          int p = nm.lastIndexOf('/'); if (p >= 0) nm = nm.substring(p + 1);
          if (soundNameValid(nm)) { JsonObject o = arr.add<JsonObject>(); o["name"] = nm; o["size"] = (uint32_t)f.size(); n++; }
        }
        f.close();
        f = dir.openNextFile();
      }
      if (f) f.close();
    }
    if (dir) dir.close();
    sdUnlock();
  }
  sendJson(200, d);
}

inline void apiSoundsDelete() {
  if (!webAuth()) return;
  String name = g_web.arg("name");
  if (!soundNameValid(name)) { sendErr(400, "Invalid file name"); return; }
  if (!g_sdOk || !sdLock()) { sendErr(503, "SD card not available"); return; }
  String path = String(DIR_ALARM) + "/" + name;
  bool ok = SD_MMC.remove(path.c_str());
  sdUnlock();
  if (!ok) { sendErr(404, "File not found"); return; }
  logI("SOUND", "deleted %s", name.c_str());
  sendOk();
}

inline void apiPreview() {
  if (!webAuth()) return;
  JsonDocument d;
  if (deserializeJson(d, g_web.arg("plain"))) { sendErr(400, "Invalid JSON"); return; }
  String name = String(d["name"] | "");
  if (name.length() && !soundNameValid(name)) { sendErr(400, "Invalid file name"); return; }
  AudioCmd c;
  c.type = name.length() ? AC_PLAY_FILE : AC_PLAY_BEEP;
  if (name.length()) snprintf(c.path, sizeof(c.path), "%s/%s", DIR_ALARM, name.c_str());
  c.volume = constrain((int)(d["volume"] | 70), 0, 100);
  c.loop = false;
  if (!audioPost(c)) { sendErr(503, "Audio engine is not available yet (arrives in Phase 2C)"); return; }
  sendOk();
}

inline void apiPreviewStop() {
  if (!webAuth()) return;
  AudioCmd c; c.type = AC_STOP;
  audioPost(c);
  sendOk();
}

// ---------- upload ----------
inline File g_upFile;
inline String g_upName, g_upTmp, g_upErr;
inline size_t g_upBytes = 0;

// ชื่อไฟล์ -> ASCII ปลอดภัย (ตัวอักษรหลายไบต์เช่นไทย -> "_" ตัวเดียว)
inline String sanitizeUploadName(String fn) {
  int p = max(fn.lastIndexOf('/'), fn.lastIndexOf('\\'));
  if (p >= 0) fn = fn.substring(p + 1);
  String o;
  for (size_t i = 0; i < fn.length(); i++) {
    uint8_t c = (uint8_t)fn[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == ' ' || c == '.' || c == '_' || c == '-';
    if (ok) o += (char)c;
    else if ((c & 0xC0) != 0x80) o += '_';
  }
  o.trim();
  while (o.startsWith(".")) o.remove(0, 1);
  if (o.length() > 64) {
    int dot = o.lastIndexOf('.');
    String ext = dot >= 0 ? o.substring(dot) : String("");
    o = o.substring(0, 64 - ext.length()) + ext;
  }
  return o;
}

inline void upAbortCleanup() {
  if (g_upFile) g_upFile.close();
  if (g_upTmp.length() && sdLock()) { SD_MMC.remove(g_upTmp.c_str()); sdUnlock(); }
}

inline void handleUploadData() {
  HTTPUpload& up = g_web.upload();
  if (up.status == UPLOAD_FILE_START) {
    g_upErr = ""; g_upName = ""; g_upBytes = 0; g_upTmp = String(DIR_ALARM) + "/_upload.tmp";
    if (!webAuthCheck(false)) { g_upErr = "auth"; return; }
    if (!g_sdOk) { g_upErr = "SD card not available"; return; }
    String name = sanitizeUploadName(up.filename);
    if (!soundNameValid(name)) { g_upErr = "Only .mp3 or .wav files are allowed"; return; }
    if (sdLock()) {
      // ทำชื่อไม่ซ้ำ
      String base = name, ext = "";
      int dot = name.lastIndexOf('.');
      if (dot > 0) { base = name.substring(0, dot); ext = name.substring(dot); }
      String cand = name; int k = 1;
      while (SD_MMC.exists((String(DIR_ALARM) + "/" + cand).c_str()) && k < 100) cand = base + "_" + String(k++) + ext;
      g_upName = cand;
      SD_MMC.remove(g_upTmp.c_str());
      g_upFile = SD_MMC.open(g_upTmp.c_str(), FILE_WRITE);
      sdUnlock();
    }
    if (!g_upFile) g_upErr = "Cannot create file on SD card";
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (g_upErr.length() || !g_upFile) return;
    g_upBytes += up.currentSize;
    if (g_upBytes > UPLOAD_MAX_BYTES) { g_upErr = "File too large (max 10 MB)"; upAbortCleanup(); return; }
    if (sdLock(5000)) {
      size_t n = g_upFile.write(up.buf, up.currentSize);
      sdUnlock();
      if (n != up.currentSize) { g_upErr = "SD write failed (card full?)"; upAbortCleanup(); }
    } else { g_upErr = "SD busy"; upAbortCleanup(); }
    esp_task_wdt_reset();
  } else if (up.status == UPLOAD_FILE_END) {
    if (g_upFile) {
      if (sdLock(5000)) {
        g_upFile.close();
        if (!g_upErr.length()) {
          String fin = String(DIR_ALARM) + "/" + g_upName;
          if (!SD_MMC.rename(g_upTmp.c_str(), fin.c_str())) { g_upErr = "Rename failed"; SD_MMC.remove(g_upTmp.c_str()); }
        } else SD_MMC.remove(g_upTmp.c_str());
        sdUnlock();
      }
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    g_upErr = "Upload aborted";
    upAbortCleanup();
  }
}

inline void handleUploadDone() {
  if (!webAuth()) return;
  if (g_upErr.length() == 0 && g_upName.length() == 0) g_upErr = "No file received";
  if (g_upErr.length()) { String e = g_upErr; g_upErr = ""; g_upName = ""; sendErr(400, e.c_str()); return; }
  logI("SOUND", "uploaded %s (%u bytes)", g_upName.c_str(), (unsigned)g_upBytes);
  JsonDocument d; d["ok"] = true; d["name"] = g_upName; d["size"] = (uint32_t)g_upBytes;
  g_upName = "";
  sendJson(200, d);
}

// ---------- settings ----------
inline void apiSettingsGet() {
  if (!webAuth()) return;
  JsonDocument d; d["ok"] = true;
  d["brightness"] = g_cfg.brightness;
  d["screensaver_s"] = g_cfg.screensaver_s;
  d["led_enabled"] = g_cfg.led_enabled;
  d["wifi_ssid"] = g_secrets.wifi_ssid;
  d["gas_url"] = g_secrets.gas_url;
  d["gas_token_set"] = g_secrets.gas_token.length() > 0;
  d["spotify_client_id"] = g_secrets.spotify_client_id;
  sendJson(200, d);
}

inline void apiSettingsPost() {
  if (!webAuth()) return;
  JsonDocument d;
  if (deserializeJson(d, g_web.arg("plain"))) { sendErr(400, "Invalid JSON"); return; }

  // ตรวจทุกช่องก่อน แล้วค่อยนำไปใช้
  String err;
  int brightness = -1, saver = -1; int led = -1;
  String ssid, pass, webpass, gasUrl, gasToken, spId;
  bool hasSsid = false, hasPass = false, hasWeb = false, hasGasUrl = false, hasGasTok = false, hasSp = false;

  if (!d["brightness"].isNull())    { brightness = constrain((int)d["brightness"], 5, 100); }
  if (!d["screensaver_s"].isNull()) { saver = constrain((int)d["screensaver_s"], 0, 3600); }
  if (!d["led_enabled"].isNull())   { led = d["led_enabled"].as<bool>() ? 1 : 0; }
  if (!d["wifi_ssid"].isNull()) {
    ssid = d["wifi_ssid"].as<String>(); ssid.trim(); hasSsid = true;
    if (ssid.length() == 0 || ssid.length() > 32) err = "Wi-Fi name must be 1-32 characters";
  }
  if (!d["wifi_pass"].isNull()) {
    pass = d["wifi_pass"].as<String>(); hasPass = pass.length() > 0;
    if (hasPass && (pass.length() < 8 || pass.length() > 63)) err = "Wi-Fi password must be 8-63 characters";
  }
  if (!d["web_pass"].isNull()) {
    webpass = d["web_pass"].as<String>(); hasWeb = webpass.length() > 0;
    if (hasWeb && (webpass.length() < 6 || webpass.length() > 32)) err = "Admin password must be 6-32 characters";
  }
  if (!d["gas_url"].isNull()) {
    gasUrl = d["gas_url"].as<String>(); gasUrl.trim(); hasGasUrl = true;
    if (gasUrl.length() > 300) err = "Script URL is too long";
    else if (gasUrl.length() && !gasUrl.startsWith("https://")) err = "Script URL must start with https://";
  }
  if (!d["gas_token"].isNull()) { gasToken = d["gas_token"].as<String>(); hasGasTok = gasToken.length() > 0; if (gasToken.length() > 100) err = "Token is too long"; }
  if (!d["spotify_client_id"].isNull()) { spId = d["spotify_client_id"].as<String>(); spId.trim(); hasSp = true; if (spId.length() > 64) err = "Client ID is too long"; }
  if (err.length()) { sendErr(400, err.c_str()); return; }

  bool restart = false;
  if (brightness >= 0) { g_cfg.brightness = brightness; setBacklight(brightness); }
  if (saver >= 0) g_cfg.screensaver_s = saver;
  if (led >= 0) g_cfg.led_enabled = led == 1;
  if (hasSsid && ssid != g_secrets.wifi_ssid) { g_secrets.wifi_ssid = ssid; restart = true; }
  if (hasPass) { g_secrets.wifi_pass = pass; restart = true; }
  if (hasWeb) g_secrets.web_pass = webpass;
  if (hasGasUrl) g_secrets.gas_url = gasUrl;
  if (hasGasTok) g_secrets.gas_token = gasToken;
  if (hasSp) g_secrets.spotify_client_id = spId;

  bool cfgOk = configSave();
  secretsSave();
  logI("CFG", "settings updated (restart=%d, sd=%d)", (int)restart, (int)cfgOk);
  JsonDocument r; r["ok"] = true; r["restart"] = restart;
  if (!cfgOk) r["warning"] = "Settings kept in memory only (SD card not available)";
  sendJson(200, r);
  if (restart) g_restartAt = millis() + 2000;
}

// ---------- หน้าเว็บ (SPA) ----------
static const char ADMIN_HTML[] PROGMEM = R"HTML(<!doctype html><html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Lumo</title>
<style>
:root{--bg:#05070A;--sf:#0B1118;--rs:#101A24;--bd:#1B2A3A;--ac:#00D4FF;--bl:#1E90FF;--tx:#E8F4FF;--t2:#7F9BB3;--ok:#19E3B1;--wa:#FFB020;--er:#FF4D6D}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;background:var(--bg);color:var(--tx);font:15px/1.5 "Noto Sans Thai","Sarabun",system-ui,sans-serif}
header{position:sticky;top:0;z-index:5;background:rgba(5,7,10,.94);border-bottom:1px solid var(--bd);padding:12px 16px;display:flex;justify-content:space-between;align-items:baseline}
header b{color:var(--ac);font-size:20px;letter-spacing:.5px}#clock{color:var(--t2);font-size:13px}
nav,main{max-width:640px;margin:0 auto;padding:0 16px}nav{display:flex;gap:8px;padding-top:14px}
nav button{flex:1;padding:10px;border-radius:10px;border:1px solid var(--bd);background:var(--sf);color:var(--t2);font:inherit;font-weight:600}
nav button.on{color:var(--bg);background:linear-gradient(90deg,var(--ac),var(--bl));border-color:transparent}
h2{font-size:18px;margin:18px 0 8px}h3{margin:0 0 8px;font-size:16px}
.mut{color:var(--t2);font-size:13px;margin:4px 0}
.card{background:var(--sf);border:1px solid var(--bd);border-radius:12px;padding:14px;margin:10px 0}
.bar{display:flex;justify-content:space-between;align-items:center}
.btn{padding:10px 16px;border:0;border-radius:10px;font:inherit;font-weight:600;color:var(--bg);background:linear-gradient(90deg,var(--ac),var(--bl));cursor:pointer}
.btn.ghost{background:var(--rs);color:var(--tx);border:1px solid var(--bd)}.btn.red{background:var(--rs);color:var(--er);border:1px solid var(--bd)}
.btn.sm{padding:6px 12px;font-size:13px}
label{display:block;margin:12px 0 4px;color:var(--t2);font-size:13px}
input[type=text],input[type=password],input[type=time],input[type=number],input[type=url],select{width:100%;padding:11px;background:var(--rs);border:1px solid var(--bd);border-radius:10px;color:var(--tx);font:inherit}
input:focus,select:focus{outline:none;border-color:var(--ac);box-shadow:0 0 0 3px rgba(0,212,255,.15)}
input[type=range]{width:100%;accent-color:var(--ac)}
.al{display:flex;justify-content:space-between;gap:10px;align-items:center}
.time{font-size:34px;font-weight:700;color:var(--ac);line-height:1.1}.off .time{color:var(--t2)}
.acts{display:flex;gap:6px;margin-top:10px;flex-wrap:wrap}
.chips{display:flex;gap:6px;flex-wrap:wrap}.chip{margin:0;padding:6px 10px;border:1px solid var(--bd);border-radius:999px;color:var(--tx);background:var(--rs);cursor:pointer}
.chip input{margin-right:4px;accent-color:var(--ac)}
.sw{appearance:none;width:46px;height:26px;border-radius:13px;background:var(--bd);position:relative;cursor:pointer;flex:none;transition:.15s}
.sw:checked{background:linear-gradient(90deg,var(--ac),var(--bl))}
.sw:after{content:"";position:absolute;top:3px;left:3px;width:20px;height:20px;border-radius:50%;background:var(--tx);transition:.15s}.sw:checked:after{left:23px;background:var(--bg)}
.ov{position:fixed;inset:0;background:rgba(0,0,0,.7);display:flex;align-items:flex-start;justify-content:center;padding:20px 12px;overflow:auto;z-index:20}
.modal{width:100%;max-width:480px}.btns{display:flex;gap:8px;margin-top:16px;justify-content:flex-end}
.prog{height:6px;background:var(--rs);border-radius:3px;margin:10px 0;overflow:hidden}.prog i{display:block;height:100%;width:0;background:linear-gradient(90deg,var(--ac),var(--bl))}
#toast{position:fixed;left:50%;bottom:20px;transform:translateX(-50%);background:var(--rs);border:1px solid var(--ac);padding:10px 16px;border-radius:10px;opacity:0;pointer-events:none;transition:.2s;max-width:90%}
#toast.show{opacity:1}#toast.bad{border-color:var(--er);color:var(--er)}
main{padding-bottom:60px}
</style></head><body>
<header><b>Lumo</b><span id=clock>--</span></header>
<nav><button id=t-alarms>Alarms</button><button id=t-sounds>Sounds</button><button id=t-settings>Settings</button></nav>
<main>
<section id=s-alarms><div class=bar><h2>Alarms</h2><button class=btn id=addAlarm>+ Add alarm</button></div><div id=alarmList></div></section>
<section id=s-sounds hidden>
 <div class=card><h3>Upload sound</h3><p class=mut>MP3 or WAV, up to 10 MB. Names are stored with letters, numbers, space . _ - only.</p>
 <input type=file id=file accept=".mp3,.wav,audio/mpeg,audio/wav"><div class=prog><i id=bar></i></div><button class=btn id=btnUp>Upload</button></div>
 <div id=soundList></div>
</section>
<section id=s-settings hidden>
 <div class=card><h3>Display</h3>
  <label>Brightness <span id=bv class=mut></span></label><input type=range id=brightness min=5 max=100>
  <label>Screen saver after (seconds, 0 = never)</label><input type=number id=saver min=0 max=3600>
  <label class=chip style="display:inline-block;margin-top:12px"><input type=checkbox id=led>Status LED</label>
  <div class=btns><button class=btn id=saveDisp>Save</button></div></div>
 <div class=card><h3>Wi-Fi</h3><p class=mut>2.4 GHz only. The device restarts after saving.</p>
  <label>Network name (SSID)</label><input type=text id=ssid maxlength=32>
  <label>Password</label><input type=password id=wpass maxlength=63 placeholder="(unchanged)" autocomplete=new-password>
  <div class=btns><button class=btn id=saveWifi>Save &amp; restart</button></div></div>
 <div class=card><h3>Admin password</h3>
  <label>New password (6-32 characters)</label><input type=password id=apass maxlength=32 autocomplete=new-password>
  <div class=btns><button class=btn id=savePass>Change password</button></div>
  <p class=mut>After changing, your browser will ask for the new password.</p></div>
 <div class=card><h3>Integrations</h3>
  <label>Google Apps Script URL</label><input type=url id=gasurl placeholder="https://script.google.com/macros/s/.../exec">
  <label>Script token</label><input type=password id=gastoken autocomplete=new-password>
  <label>Spotify Client ID</label><input type=text id=spid maxlength=64>
  <div class=btns><button class=btn id=saveInt>Save</button></div></div>
</section>
</main><div id=toast></div>
<script>
const $=(s,r=document)=>r.querySelector(s);
const DAYS=['Mon','Tue','Wed','Thu','Fri','Sat','Sun'];let sounds=[];
function h(tag,attrs,...kids){const e=document.createElement(tag);for(const k in(attrs||{})){const v=attrs[k];if(k==='class')e.className=v;else if(k.startsWith('on'))e.addEventListener(k.slice(2),v);else if(v!==false&&v!=null)e.setAttribute(k,v===true?'':v)}for(const c of kids.flat())e.append(c instanceof Node?c:document.createTextNode(c==null?'':String(c)));return e}
function toast(m,bad){const t=$('#toast');t.textContent=m;t.className=bad?'show bad':'show';clearTimeout(toast.t);toast.t=setTimeout(()=>t.className='',3500)}
async function api(method,url,body){const o={method,headers:{}};if(body!==undefined){o.headers['Content-Type']='application/json';o.body=JSON.stringify(body)}
 const r=await fetch(url,o);let j={};try{j=await r.json()}catch(e){}if(!r.ok||j.ok===false)throw new Error(j.error||('HTTP '+r.status));return j}
const fmtSize=n=>n>1048576?(n/1048576).toFixed(1)+' MB':Math.max(1,Math.round(n/1024))+' KB';
function show(n){for(const s of['alarms','sounds','settings']){$('#s-'+s).hidden=s!==n;$('#t-'+s).classList.toggle('on',s===n)}
 if(n==='settings')loadSettings().catch(e=>toast(e.message,1));if(n==='sounds')loadSounds().catch(e=>toast(e.message,1))}
async function loadSounds(){const j=await api('GET','/api/sounds');sounds=j.sounds;const box=$('#soundList');box.replaceChildren();
 if(!j.sd)box.append(h('p',{class:'mut'},'SD card not available.'));
 else if(!sounds.length)box.append(h('p',{class:'mut'},'No sound files yet. Alarms use the built-in beep.'));
 for(const s of sounds)box.append(h('div',{class:'card al'},h('div',{},h('div',{},s.name),h('div',{class:'mut'},fmtSize(s.size))),
  h('div',{class:'acts'},h('button',{class:'btn ghost sm',onclick:()=>preview(s.name,70)},'Play'),
  h('button',{class:'btn red sm',onclick:async()=>{if(!confirm('Delete '+s.name+'?'))return;try{await api('DELETE','/api/sounds?name='+encodeURIComponent(s.name));loadSounds()}catch(e){toast(e.message,1)}}},'Delete'))))}
async function preview(name,vol){try{await api('POST','/api/preview',{name,volume:+vol});toast('Playing on device')}catch(e){toast(e.message,1)}}
const daysText=a=>!a.days.length?'Once':a.days.length==7?'Every day':a.days.map(d=>DAYS[d-1]).join(' ');
function alarmCard(a){const sw=h('input',{type:'checkbox',class:'sw'});sw.checked=a.enabled;
 sw.onchange=async()=>{a.enabled=sw.checked;try{await api('POST','/api/alarms',a);card.classList.toggle('off',!a.enabled)}catch(e){a.enabled=!a.enabled;sw.checked=a.enabled;toast(e.message,1)}};
 const card=h('div',{class:'card'+(a.enabled?'':' off')},h('div',{class:'al'},h('div',{},h('div',{class:'time'},a.time),h('div',{},a.label),
  h('div',{class:'mut'},daysText(a)+' · '+(a.sound||'Built-in beep')+' · vol '+a.volume+'%')),sw),
  h('div',{class:'acts'},h('button',{class:'btn ghost sm',onclick:()=>editor(a)},'Edit'),
  h('button',{class:'btn red sm',onclick:async()=>{if(!confirm('Delete alarm "'+a.label+'"?'))return;try{await api('DELETE','/api/alarms?id='+a.id);loadAlarms()}catch(e){toast(e.message,1)}}},'Delete')));return card}
async function loadAlarms(){const j=await api('GET','/api/alarms');const box=$('#alarmList');box.replaceChildren();
 if(!j.alarms.length)box.append(h('p',{class:'mut'},'No alarms yet. Tap "Add alarm".'));
 j.alarms.sort((x,y)=>x.time.localeCompare(y.time));for(const a of j.alarms)box.append(alarmCard(a))}
function editor(a){a=a||{id:0,label:'',time:'07:00',days:[1,2,3,4,5],enabled:true,sound:'',volume:70};
 const label=h('input',{type:'text',maxlength:60,value:a.label,placeholder:'Alarm name (any language)'});
 const time=h('input',{type:'time',value:a.time,required:true});
 const days=DAYS.map((n,i)=>{const c=h('input',{type:'checkbox'});c.checked=a.days.includes(i+1);return{c,el:h('label',{class:'chip'},c,n)}});
 const snd=h('select',{},h('option',{value:''},'Built-in beep'),...sounds.map(s=>h('option',{value:s.name},s.name)));
 if(a.sound&&![...snd.options].some(o=>o.value===a.sound))snd.append(h('option',{value:a.sound},a.sound+' (missing)'));snd.value=a.sound;
 const vol=h('input',{type:'range',min:0,max:100,value:a.volume});const volv=h('span',{class:'mut'},a.volume+'%');vol.oninput=()=>volv.textContent=vol.value+'%';
 const ov=h('div',{class:'ov'});const close=()=>ov.remove();
 ov.append(h('div',{class:'card modal'},h('h3',{},a.id?'Edit alarm':'New alarm'),
  h('label',{},'Name'),label,h('label',{},'Time'),time,h('label',{},'Repeat (none = once)'),h('div',{class:'chips'},days.map(d=>d.el)),
  h('label',{},'Sound'),snd,h('label',{},'Volume ',volv),vol,
  h('div',{class:'btns'},h('button',{class:'btn ghost',type:'button',onclick:()=>preview(snd.value,vol.value)},'Preview'),
   h('button',{class:'btn ghost',type:'button',onclick:close},'Cancel'),
   h('button',{class:'btn',type:'button',onclick:async()=>{try{
    const r=await api('POST','/api/alarms',{id:a.id,label:label.value.trim(),time:time.value,days:days.map((d,i)=>d.c.checked?i+1:0).filter(Boolean),enabled:a.enabled,sound:snd.value,volume:+vol.value});
    close();toast(r.warning||'Saved',!!r.warning);loadAlarms()}catch(e){toast(e.message,1)}}},'Save'))));
 document.body.append(ov)}
function upload(file){return new Promise((res,rej)=>{const x=new XMLHttpRequest();x.open('POST','/upload');
 x.upload.onprogress=e=>{if(e.lengthComputable)$('#bar').style.width=(100*e.loaded/e.total)+'%'};
 x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}x.status==200&&j.ok?res(j):rej(new Error(j.error||('HTTP '+x.status)))};
 x.onerror=()=>rej(new Error('Network error'));const f=new FormData();f.append('file',file,file.name);x.send(f)})}
async function loadSettings(){const s=await api('GET','/api/settings');
 $('#brightness').value=s.brightness;$('#bv').textContent=s.brightness+'%';$('#saver').value=s.screensaver_s;$('#led').checked=s.led_enabled;
 $('#ssid').value=s.wifi_ssid;$('#gasurl').value=s.gas_url;$('#gastoken').placeholder=s.gas_token_set?'(saved - leave empty to keep)':'';$('#spid').value=s.spotify_client_id}
async function save(body){try{const r=await api('POST','/api/settings',body);toast(r.restart?'Saved. Device is restarting...':(r.warning||'Saved'),!!r.warning)}catch(e){toast(e.message,1)}}
async function status(){try{const r=await fetch('/api/status');const j=await r.json();
 if(!j.time_valid){$('#clock').textContent='time not synced';return}
 const d=new Date((j.epoch+25200)*1000),p=n=>String(n).padStart(2,'0');
 $('#clock').textContent=d.getUTCFullYear()+'-'+p(d.getUTCMonth()+1)+'-'+p(d.getUTCDate())+' '+p(d.getUTCHours())+':'+p(d.getUTCMinutes())+' · v'+j.version}catch(e){}}
for(const n of['alarms','sounds','settings'])$('#t-'+n).onclick=()=>show(n);
$('#addAlarm').onclick=()=>editor();
$('#brightness').oninput=e=>$('#bv').textContent=e.target.value+'%';
$('#btnUp').onclick=async()=>{const f=$('#file').files[0];if(!f)return toast('Choose a file first',1);if(f.size>10485760)return toast('File too large (max 10 MB)',1);
 $('#bar').style.width='0';try{const j=await upload(f);toast('Uploaded '+j.name);$('#file').value='';loadSounds()}catch(e){toast(e.message,1)}$('#bar').style.width='0'};
$('#saveDisp').onclick=()=>save({brightness:+$('#brightness').value,screensaver_s:+$('#saver').value,led_enabled:$('#led').checked});
$('#saveWifi').onclick=()=>{const b={wifi_ssid:$('#ssid').value};if($('#wpass').value)b.wifi_pass=$('#wpass').value;save(b)};
$('#savePass').onclick=()=>{if($('#apass').value.length<6)return toast('Use 6-32 characters',1);save({web_pass:$('#apass').value})};
$('#saveInt').onclick=()=>{const b={gas_url:$('#gasurl').value,spotify_client_id:$('#spid').value};if($('#gastoken').value)b.gas_token=$('#gastoken').value;save(b)};
show('alarms');loadSounds().then(loadAlarms).catch(e=>toast(e.message,1));status();setInterval(status,15000);
</script></body></html>)HTML";

inline void handleAdminRoot() {
  if (!webAuth()) return;
  g_web.sendHeader("Cache-Control", "no-store");
  g_web.send_P(200, "text/html; charset=utf-8", ADMIN_HTML);
}

// ลงทะเบียนก่อน webStartStation() (WebServer ใช้ handler ตัวแรกที่ตรง)
inline void webRegisterAdminRoutes() {
  static bool done = false;
  if (done) return;
  done = true;
  static const char* keys[] = {"Authorization"};
  g_web.collectHeaders(keys, 1);
  g_web.on("/", HTTP_GET, handleAdminRoot);
  g_web.on("/api/alarms", HTTP_GET, apiAlarmsGet);
  g_web.on("/api/alarms", HTTP_POST, apiAlarmsPost);
  g_web.on("/api/alarms", HTTP_DELETE, apiAlarmsDelete);
  g_web.on("/api/sounds", HTTP_GET, apiSoundsGet);
  g_web.on("/api/sounds", HTTP_DELETE, apiSoundsDelete);
  g_web.on("/api/preview", HTTP_POST, apiPreview);
  g_web.on("/api/preview/stop", HTTP_POST, apiPreviewStop);
  g_web.on("/api/settings", HTTP_GET, apiSettingsGet);
  g_web.on("/api/settings", HTTP_POST, apiSettingsPost);
  g_web.on("/upload", HTTP_POST, handleUploadDone, handleUploadData);
}