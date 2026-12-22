#pragma once
// Wi-Fi + NTP + mDNS ทำงานใน task บน CORE_NET — UI อ่านสถานะจาก g_net เท่านั้น
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "esp_task_wdt.h"
#include "app_config.h"
#include "hal/storage.hpp"
#include "hal/log.hpp"
#include "hal/web.hpp"
#include "hal/web_admin.hpp"

enum WifiState : uint8_t { WS_IDLE, WS_CONNECTING, WS_CONNECTED, WS_RETRY, WS_AP_SETUP };

struct NetStatus {
  volatile WifiState wifi = WS_IDLE;
  volatile bool timeSynced = false;
  volatile int8_t rssi = -127;
  char ip[16] = "-";
  char ssid[33] = "";
};
inline NetStatus g_net;

inline void netTask(void*) {
  esp_task_wdt_add(nullptr);

  if (g_secrets.wifi_ssid.length() == 0) {       // ยังไม่เคยตั้งค่า -> โหมด Setup
    g_net.wifi = WS_AP_SETUP;
    webStartSetupPortal();
    for (;;) { esp_task_wdt_reset(); vTaskDelay(pdMS_TO_TICKS(1000)); }
  }

  strlcpy(g_net.ssid, g_secrets.wifi_ssid.c_str(), sizeof(g_net.ssid));
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(DEFAULT_HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);                          // เว็บตอบเร็วขึ้น (อุปกรณ์เสียบไฟตลอด)

  const uint32_t BACKOFF_MIN_MS = 5000, BACKOFF_MAX_MS = 60000;
  uint32_t backoff = BACKOFF_MIN_MS, tTry = millis();
  bool mdnsUp = false;
  logI("NET", "connecting to '%s'", g_net.ssid);
  g_net.wifi = WS_CONNECTING;
  WiFi.begin(g_secrets.wifi_ssid.c_str(), g_secrets.wifi_pass.c_str());

  for (;;) {
    esp_task_wdt_reset();
    wl_status_t s = WiFi.status();
    if (s == WL_CONNECTED) {
      if (g_net.wifi != WS_CONNECTED) {
        g_net.wifi = WS_CONNECTED;
        backoff = BACKOFF_MIN_MS;
        strlcpy(g_net.ip, WiFi.localIP().toString().c_str(), sizeof(g_net.ip));
        logI("NET", "connected ip=%s rssi=%d", g_net.ip, (int)WiFi.RSSI());
        configTzTime(TZ_POSIX, NTP_SERVER_1, NTP_SERVER_2, NTP_SERVER_3);
        if (mdnsUp) MDNS.end();
        mdnsUp = MDNS.begin(MDNS_HOSTNAME);
        if (mdnsUp) MDNS.addService("http", "tcp", 80);
        logI("NET", "mDNS http://%s.local %s", MDNS_HOSTNAME, mdnsUp ? "ok" : "FAILED");
        webRegisterAdminRoutes();
        webStartStation();
      }
      g_net.rssi = (int8_t)WiFi.RSSI();
      if (!g_net.timeSynced && timeIsValid()) { g_net.timeSynced = true; logI("NET", "NTP synced"); }
    } else {
      if (g_net.wifi == WS_CONNECTED) {
        logI("NET", "connection lost");
        g_net.wifi = WS_RETRY; tTry = millis();
      }
      if (millis() - tTry > backoff) {           // retry แบบ backoff 5 -> 60 วินาที
        uint32_t nextWait = min((uint32_t)(backoff * 2), BACKOFF_MAX_MS);
        logI("NET", "reconnect (status=%d, next wait %lus)", (int)s, (unsigned long)(nextWait / 1000));
        WiFi.disconnect();
        WiFi.begin(g_secrets.wifi_ssid.c_str(), g_secrets.wifi_pass.c_str());
        tTry = millis();
        g_net.wifi = WS_CONNECTING;
        backoff = nextWait;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}