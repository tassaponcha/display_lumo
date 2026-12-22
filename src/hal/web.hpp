#pragma once
// เว็บเซิร์ฟเวอร์ (WebServer ของ core) รันใน task ของตัวเอง
// 2A: หน้า Setup (AP "Lumo-Setup") + หน้าสถานะ — 2B จะเพิ่มหน้าจัดการนาฬิกาปลุก
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include "esp_task_wdt.h"
#include "app_config.h"
#include "hal/storage.hpp"
#include "hal/log.hpp"

inline WebServer g_web(80);
inline DNSServer g_dns;
inline bool g_webSetupMode = false;
inline bool g_webStarted = false;
inline uint32_t g_restartAt = 0;
inline String g_scanOpts;

static const char WEB_CSS[] PROGMEM = R"CSS(
*{box-sizing:border-box}
body{margin:0;background:#05070A;color:#E8F4FF;font:15px/1.5 "Noto Sans Thai","Sarabun",system-ui,sans-serif}
main{max-width:520px;margin:0 auto;padding:20px 16px}
h1{font-size:22px;margin:0 0 4px;color:#00D4FF;letter-spacing:.5px}
.mut{color:#7F9BB3;margin:0 0 16px}
.card{background:#0B1118;border:1px solid #1B2A3A;border-radius:12px;padding:16px;margin:12px 0}
label{display:block;margin:12px 0 4px;color:#7F9BB3;font-size:13px}
input{width:100%;padding:12px;background:#101A24;border:1px solid #1B2A3A;border-radius:10px;color:#E8F4FF;font-size:16px}
input:focus{outline:none;border-color:#00D4FF;box-shadow:0 0 0 3px rgba(0,212,255,.15)}
button{width:100%;margin-top:18px;padding:13px;border:0;border-radius:12px;font-size:16px;font-weight:600;color:#05070A;background:linear-gradient(90deg,#00D4FF,#1E90FF)}
table{width:100%;border-collapse:collapse}
td{padding:8px 0;border-bottom:1px solid #1B2A3A}
td:first-child{color:#7F9BB3}td:last-child{text-align:right}
.ok{color:#19E3B1}.er{color:#FF4D6D}
)CSS";

inline String htmlEscape(const String& s) {
  String o; o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

inline String pageHead(const char* title) {
  String h; h.reserve(2600);
  h += F("<!doctype html><html><head><meta charset=utf-8>"
         "<meta name=viewport content='width=device-width,initial-scale=1'><title>");
  h += title;
  h += F("</title><style>"); h += FPSTR(WEB_CSS); h += F("</style></head><body><main>");
  return h;
}
inline const char* pageTail() { return "</main></body></html>"; }

// ---------- หน้า Setup (AP) ----------
inline void handleSetupRoot() {
  String h = pageHead("Lumo Setup");
  h += F("<h1>Lumo Setup</h1><p class=mut>Connect Lumo to your Wi-Fi (2.4 GHz only).</p>"
         "<form class=card method=post action=/save>"
         "<label>Wi-Fi name (SSID)</label>"
         "<input name=ssid list=nets maxlength=32 required autocomplete=off><datalist id=nets>");
  h += g_scanOpts;
  h += F("</datalist><label>Wi-Fi password (leave empty for an open network)</label>"
         "<input name=pass type=password maxlength=63>"
         "<label>Admin password for this device (6-32 characters)</label>"
         "<input name=webpass type=password minlength=6 maxlength=32 required>"
         "<button>Save &amp; restart</button></form>");
  h += pageTail();
  g_web.send(200, "text/html; charset=utf-8", h);
}

inline void handleSetupSave() {
  String ssid = g_web.arg("ssid"), pass = g_web.arg("pass"), wp = g_web.arg("webpass");
  String err;
  if (ssid.length() == 0 || ssid.length() > 32) err = "SSID must be 1-32 characters.";
  else if (pass.length() != 0 && (pass.length() < 8 || pass.length() > 63)) err = "Wi-Fi password must be 8-63 characters (or empty).";
  else if (wp.length() < 6 || wp.length() > 32) err = "Admin password must be 6-32 characters.";
  String h = pageHead("Lumo Setup");
  if (err.length()) {
    h += F("<h1>Check your input</h1><p class=er>"); h += err;
    h += F("</p><p><a href=/ style='color:#00D4FF'>Back</a></p>");
    h += pageTail();
    g_web.send(400, "text/html; charset=utf-8", h);
    return;
  }
  g_secrets.wifi_ssid = ssid; g_secrets.wifi_pass = pass; g_secrets.web_pass = wp;
  secretsSave();
  logI("WEB", "setup saved (ssid=%s), restarting", ssid.c_str());
  h += F("<h1>Saved</h1><p class=mut>Lumo is restarting. Reconnect your phone to your normal Wi-Fi, "
         "then open <b>http://assistant.local</b> (or the IP shown on the Lumo screen).</p>");
  h += pageTail();
  g_web.send(200, "text/html; charset=utf-8", h);
  g_restartAt = millis() + 2000;
}

// ---------- หน้าสถานะ (STA) ----------
inline void handleStationRoot() {
  char tbuf[24] = "-";
  if (timeIsValid()) {
    time_t now = time(nullptr); struct tm ti; localtime_r(&now, &ti);
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &ti);
  }
  String h = pageHead("Lumo");
  h += F("<h1>Lumo</h1><p class=mut>Desk Assistant &middot; v"); h += FW_VERSION; h += F("</p><div class=card><table>");
  auto row = [&](const char* k, const String& v) {
    h += F("<tr><td>"); h += k; h += F("</td><td>"); h += v; h += F("</td></tr>");
  };
  row("Time (ICT)", tbuf);
  row("Wi-Fi", htmlEscape(WiFi.SSID()));
  row("Signal", String(WiFi.RSSI()) + " dBm");
  row("IP", WiFi.localIP().toString());
  row("SD card", g_sdOk ? "<span class=ok>OK</span>" : "<span class=er>Not found</span>");
  row("Free heap", String(ESP.getFreeHeap() / 1024) + " KB");
  row("Free PSRAM", String(ESP.getFreePsram() / 1024) + " KB");
  row("Uptime", String(millis() / 60000) + " min");
  h += F("</table></div><p class=mut>The alarm control panel arrives in the next update.</p>");
  h += pageTail();
  g_web.send(200, "text/html; charset=utf-8", h);
}

inline void handleApiStatus() {
  JsonDocument d;
  d["name"] = FW_NAME; d["version"] = FW_VERSION;
  d["time_valid"] = timeIsValid(); d["epoch"] = (uint32_t)time(nullptr);
  d["rssi"] = WiFi.RSSI(); d["sd"] = g_sdOk;
  d["heap"] = ESP.getFreeHeap(); d["psram"] = ESP.getFreePsram();
  String js; serializeJson(d, js);
  g_web.send(200, "application/json", js);
}

// ---------- task ----------
inline void webTask(void*) {
  esp_task_wdt_add(nullptr);
  for (;;) {
    if (g_webSetupMode) g_dns.processNextRequest();
    g_web.handleClient();
    if (g_restartAt && millis() > g_restartAt) ESP.restart();
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

inline void webStartTask() {
  if (g_webStarted) return;
  g_webStarted = true;
  xTaskCreatePinnedToCore(webTask, "web", 8192, nullptr, PRIO_NET, nullptr, CORE_NET);
}

inline void webStartSetupPortal() {
  esp_task_wdt_reset();
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(100);
  int n = WiFi.scanNetworks();               // สแกนก่อนเปิด AP (ใช้เป็นรายการแนะนำ SSID)
  g_scanOpts = "";
  for (int i = 0; i < n && i < 20; i++) {
    String s = WiFi.SSID(i);
    if (s.length()) g_scanOpts += "<option value=\"" + htmlEscape(s) + "\">";
  }
  WiFi.scanDelete();
  esp_task_wdt_reset();
  WiFi.mode(WIFI_AP);
  WiFi.softAP(SETUP_AP_SSID);                // AP เปิด (ไม่มีรหัส) ใช้เฉพาะตอน setup
  delay(200);
  g_dns.setErrorReplyCode(DNSReplyCode::NoError);
  g_dns.start(53, "*", WiFi.softAPIP());
  g_webSetupMode = true;
  g_web.on("/", HTTP_GET, handleSetupRoot);
  g_web.on("/save", HTTP_POST, handleSetupSave);
  g_web.onNotFound([]() {
    g_web.sendHeader("Location", "http://192.168.4.1/", true);
    g_web.send(302, "text/plain", "");
  });
  g_web.begin();
  webStartTask();
  logI("WEB", "setup portal: join '%s' then open http://%s", SETUP_AP_SSID, WiFi.softAPIP().toString().c_str());
}

inline void webStartStation() {
  if (g_webStarted) return;
  g_web.on("/", HTTP_GET, handleStationRoot);
  g_web.on("/api/status", HTTP_GET, handleApiStatus);
  g_web.onNotFound([]() { g_web.send(404, "text/plain", "Not found"); });
  g_web.begin();
  webStartTask();
  logI("WEB", "server started on port 80");
}