#pragma once
// โมเดลนาฬิกาปลุก + เก็บ/โหลด /config/alarms.json
#include <Arduino.h>
#include <vector>
#include <ArduinoJson.h>
#include "app_config.h"
#include "hal/storage.hpp"

#define MAX_ALARMS 32

struct Alarm {
  uint32_t id = 0;
  String   label;
  uint8_t  hour = 7, minute = 0;
  uint8_t  days = 0;          // bit0=Mon ... bit6=Sun ; 0 = ปลุกครั้งเดียว
  bool     enabled = true;
  String   sound;             // ชื่อไฟล์ใน /alarm หรือ "" = beep ในตัว
  uint8_t  volume = 70;       // 0-100
};

inline std::vector<Alarm> g_alarms;
inline uint32_t g_alarmNextId = 1;
inline uint32_t g_alarmsRev = 0;               // เพิ่มทุกครั้งที่แก้ (scheduler ใช้เช็กการเปลี่ยนแปลง)
inline SemaphoreHandle_t g_alarmMutex = nullptr;

inline bool alarmsLock(uint32_t ms = 1000) {
  return g_alarmMutex && xSemaphoreTake(g_alarmMutex, pdMS_TO_TICKS(ms)) == pdTRUE;
}
inline void alarmsUnlock() { if (g_alarmMutex) xSemaphoreGive(g_alarmMutex); }

// ชื่อไฟล์เสียงที่อนุญาต: ASCII ปลอดภัย + นามสกุล .mp3/.wav
inline bool soundNameValid(const String& n) {
  if (n.length() == 0 || n.length() > 64 || n[0] == '.') return false;
  for (size_t i = 0; i < n.length(); i++) {
    char c = n[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == ' ' || c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  String l = n; l.toLowerCase();
  return l.endsWith(".mp3") || l.endsWith(".wav");
}

inline void alarmToJson(const Alarm& a, JsonObject o) {
  char t[8]; snprintf(t, sizeof(t), "%02u:%02u", a.hour, a.minute);
  o["id"] = a.id;
  o["label"] = a.label;
  o["time"] = t;
  JsonArray da = o["days"].to<JsonArray>();
  for (int i = 0; i < 7; i++) if (a.days & (1 << i)) da.add(i + 1);   // 1=Mon .. 7=Sun
  o["enabled"] = a.enabled;
  o["sound"] = a.sound;
  o["volume"] = a.volume;
}

inline bool alarmParse(JsonObjectConst o, Alarm& a, String& err) {
  const char* t = o["time"] | "";
  int h = -1, m = -1;
  if (sscanf(t, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) { err = "Invalid time (use HH:MM)"; return false; }
  a.hour = h; a.minute = m;
  a.label = String(o["label"] | "");
  a.label.trim();
  if (a.label.length() > 120) { err = "Name is too long"; return false; }
  if (a.label.length() == 0) a.label = "Alarm";
  a.days = 0;
  JsonArrayConst da = o["days"].as<JsonArrayConst>();
  for (JsonVariantConst v : da) {
    int d = v.as<int>();
    if (d >= 1 && d <= 7) a.days |= (1 << (d - 1));
  }
  a.enabled = o["enabled"] | true;
  String s = String(o["sound"] | "");
  if (s.length() && !soundNameValid(s)) { err = "Invalid sound file name"; return false; }
  a.sound = s;
  a.volume = constrain((int)(o["volume"] | 70), 0, 100);
  return true;
}

inline bool alarmsLoad() {
  g_alarms.clear();
  g_alarmNextId = 1;
  String js;
  if (!sdReadFile(PATH_ALARMS, js)) return false;
  JsonDocument d;
  if (deserializeJson(d, js)) { Serial.println("[ALARM] alarms.json invalid JSON"); return false; }
  g_alarmNextId = d["next_id"] | 1;
  for (JsonObjectConst o : d["alarms"].as<JsonArrayConst>()) {
    Alarm a; String err;
    if (!alarmParse(o, a, err)) { Serial.printf("[ALARM] skip invalid entry: %s\n", err.c_str()); continue; }
    a.id = o["id"] | 0;
    if (a.id == 0) a.id = g_alarmNextId++;
    if (a.id >= g_alarmNextId) g_alarmNextId = a.id + 1;
    g_alarms.push_back(a);
    if (g_alarms.size() >= MAX_ALARMS) break;
  }
  return true;
}

// เรียกขณะถือ alarmsLock() อยู่
inline bool alarmsSaveLocked() {
  g_alarmsRev++;
  JsonDocument d;
  d["next_id"] = g_alarmNextId;
  JsonArray arr = d["alarms"].to<JsonArray>();
  for (const Alarm& a : g_alarms) alarmToJson(a, arr.add<JsonObject>());
  String js; serializeJsonPretty(d, js);
  return sdWriteFileAtomic(PATH_ALARMS, js);
}

inline void alarmsInit() {
  if (!g_alarmMutex) g_alarmMutex = xSemaphoreCreateMutex();
  if (g_sdOk) {
    if (!alarmsLoad() && !SD_MMC.exists(PATH_ALARMS)) {
      if (alarmsLock()) { alarmsSaveLocked(); alarmsUnlock(); }     // สร้างไฟล์ว่าง
    }
  }
  Serial.printf("[ALARM] loaded %u alarm(s)\n", (unsigned)g_alarms.size());
}