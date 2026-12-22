#pragma once
// SD_MMC (mount มี timeout) + mutex + อ่าน/เขียนไฟล์แบบ atomic + config/secrets
#include <Arduino.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "app_config.h"

inline bool g_sdOk = false;
inline bool g_sd1bit = false;
inline SemaphoreHandle_t g_sdMutex = nullptr;

inline bool sdLock(uint32_t ms = 2000) {
  return g_sdMutex && xSemaphoreTake(g_sdMutex, pdMS_TO_TICKS(ms)) == pdTRUE;
}
inline void sdUnlock() { if (g_sdMutex) xSemaphoreGive(g_sdMutex); }

inline volatile bool g_sdDone = false, g_sdMountOk = false;

inline void sdMountTask(void*) {
  SD_MMC.setPins(PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0, PIN_SD_D1, PIN_SD_D2, PIN_SD_D3);
  bool ok = SD_MMC.begin(SD_MOUNT, false, false, SD_FREQ_DEFAULT_KHZ);
  if (!ok) {
    SD_MMC.end();
    SD_MMC.setPins(PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0);
    ok = SD_MMC.begin(SD_MOUNT, true, false, SD_FREQ_DEFAULT_KHZ);
    g_sd1bit = ok;
  }
  g_sdMountOk = ok;
  g_sdDone = true;
  vTaskDelete(nullptr);
}

// mount ใน task แยก รอสูงสุด timeoutMs — ไม่ค้างถ้าไม่มีการ์ด
inline bool storageInit(uint32_t timeoutMs = 8000) {
  if (!g_sdMutex) g_sdMutex = xSemaphoreCreateMutex();
  g_sdDone = false; g_sdMountOk = false;
  xTaskCreatePinnedToCore(sdMountTask, "sdmount", 6144, nullptr, 1, nullptr, CORE_NET);
  uint32_t t0 = millis();
  while (!g_sdDone && millis() - t0 < timeoutMs) delay(20);
  if (!g_sdDone || !g_sdMountOk) {
    Serial.println("[SD] not available (timeout or mount failed) -> running without SD");
    g_sdOk = false;
    return false;
  }
  g_sdOk = true;
  const char* dirs[] = {DIR_CONFIG, DIR_ALARM, DIR_WEB, DIR_CACHE, DIR_LOGS, DIR_FONTS};
  for (const char* d : dirs) if (!SD_MMC.exists(d)) SD_MMC.mkdir(d);
  Serial.printf("[SD] mounted (%s-bit) %llu MB\n", g_sd1bit ? "1" : "4",
                (unsigned long long)(SD_MMC.cardSize() / (1024ULL * 1024ULL)));
  return true;
}

inline bool sdReadFile(const char* path, String& out, size_t maxLen = 32768) {
  out = "";
  if (!g_sdOk || !sdLock()) return false;
  bool ok = false;
  File f = SD_MMC.open(path, FILE_READ);
  if (f) {
    if (f.size() <= maxLen) { out = f.readString(); ok = true; }
    f.close();
  }
  sdUnlock();
  return ok;
}

// เขียนไฟล์ชั่วคราวก่อนแล้ว rename — ไฟล์เดิมไม่เสียถ้าไฟดับกลางคัน
inline bool sdWriteFileAtomic(const char* path, const String& data) {
  if (!g_sdOk || !sdLock()) return false;
  String tmp = String(path) + ".tmp";
  bool ok = false;
  File f = SD_MMC.open(tmp.c_str(), FILE_WRITE);
  if (f) {
    size_t n = f.print(data);
    f.close();
    ok = (n == data.length());
  }
  if (ok) { SD_MMC.remove(path); ok = SD_MMC.rename(tmp.c_str(), path); }
  sdUnlock();
  return ok;
}

// ---------- config.json ----------
struct AppConfig {
  uint8_t  brightness = 100;     // 5-100
  uint16_t screensaver_s = 60;   // 0 = ไม่เปิด
  bool     led_enabled = true;
};
inline AppConfig g_cfg;

inline bool configLoad() {
  String js;
  if (!sdReadFile(PATH_CONFIG, js)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, js)) return false;
  g_cfg.brightness    = constrain((int)(doc["brightness"] | 100), 5, 100);
  g_cfg.screensaver_s = doc["screensaver_s"] | 60;
  g_cfg.led_enabled   = doc["led_enabled"] | true;
  return true;
}

inline bool configSave() {
  JsonDocument doc;
  doc["brightness"] = g_cfg.brightness;
  doc["screensaver_s"] = g_cfg.screensaver_s;
  doc["led_enabled"] = g_cfg.led_enabled;
  String js; serializeJsonPretty(doc, js);
  return sdWriteFileAtomic(PATH_CONFIG, js);
}

// ---------- secrets (SD + สำรองใน NVS) ----------
struct Secrets {
  String wifi_ssid, wifi_pass, web_pass;
  String gas_url, gas_token, spotify_client_id;   // ใช้ใน Phase 3-4
};
inline Secrets g_secrets;

inline void secretsLoad() {
  Preferences p;
  p.begin("lumo", false);
  g_secrets.wifi_ssid = p.getString("wifi_ssid", "");
  g_secrets.wifi_pass = p.getString("wifi_pass", "");
  g_secrets.web_pass  = p.getString("web_pass", "");
  g_secrets.gas_url   = p.getString("gas_url", "");
  g_secrets.gas_token = p.getString("gas_token", "");
  g_secrets.spotify_client_id = p.getString("spotify_id", "");
  p.end();

  String js;
  if (sdReadFile(PATH_SECRETS, js)) {       // ค่าใน SD ชนะ NVS ถ้ามี
    JsonDocument doc;
    if (!deserializeJson(doc, js)) {
      String v = String(doc["wifi_ssid"] | "");
      if (v.length()) {
        g_secrets.wifi_ssid = v;
        g_secrets.wifi_pass = String(doc["wifi_pass"] | "");
      }
      v = String(doc["web_pass"] | "");           if (v.length()) g_secrets.web_pass = v;
      v = String(doc["gas_url"] | "");            if (v.length()) g_secrets.gas_url = v;
      v = String(doc["gas_token"] | "");          if (v.length()) g_secrets.gas_token = v;
      v = String(doc["spotify_client_id"] | "");  if (v.length()) g_secrets.spotify_client_id = v;
    }
  }
}

inline bool secretsSave() {
  Preferences p;
  p.begin("lumo", false);
  p.putString("wifi_ssid", g_secrets.wifi_ssid);
  p.putString("wifi_pass", g_secrets.wifi_pass);
  p.putString("web_pass",  g_secrets.web_pass);
  p.putString("gas_url",   g_secrets.gas_url);
  p.putString("gas_token", g_secrets.gas_token);
  p.putString("spotify_id", g_secrets.spotify_client_id);
  p.end();
  JsonDocument doc;
  doc["wifi_ssid"] = g_secrets.wifi_ssid;
  doc["wifi_pass"] = g_secrets.wifi_pass;
  doc["web_pass"]  = g_secrets.web_pass;
  doc["gas_url"]   = g_secrets.gas_url;
  doc["gas_token"] = g_secrets.gas_token;
  doc["spotify_client_id"] = g_secrets.spotify_client_id;
  String js; serializeJsonPretty(doc, js);
  return sdWriteFileAtomic(PATH_SECRETS, js);   // ถ้าไม่มี SD ยังมี NVS สำรอง
}