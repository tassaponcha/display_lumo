#pragma once
// ตัวตั้งปลุก: เช็กเวลา/วันทุก 1 วินาที, สั่งเสียง, จัดการ STOP / Snooze / ปุ่ม BOOT
// ไม่แตะ LVGL — UI อ่านสถานะจาก g_ring และสั่งผ่าน g_ringCmd
#include <Arduino.h>
#include <time.h>
#include <vector>
#include "esp_task_wdt.h"
#include "app_config.h"
#include "hal/storage.hpp"
#include "hal/log.hpp"
#include "hal/alarms.hpp"
#include "hal/audio_cmd.hpp"
#include "hal/backlight.hpp"

#ifndef ALARM_SNOOZE_MIN
#define ALARM_SNOOZE_MIN 5        // เลื่อนปลุกกี่นาที
#endif
#ifndef ALARM_AUTOSTOP_S
#define ALARM_AUTOSTOP_S 300      // ไม่มีใครกด -> หยุดเองหลังกี่วินาที
#endif

enum RingState : uint8_t { RING_IDLE = 0, RING_RINGING = 1, RING_SNOOZED = 2 };
enum RingCmd   : uint8_t { RC_NONE = 0, RC_STOP = 1, RC_SNOOZE = 2 };

struct RingInfo {
  volatile RingState state = RING_IDLE;
  volatile uint32_t seq = 0;            // เพิ่มทุกครั้งที่สถานะเปลี่ยน (UI ใช้ตรวจ)
  volatile uint32_t alarmId = 0;
  volatile uint32_t snoozeLeftS = 0;
  char label[384] = "";
  char timeText[8] = "";
};
inline RingInfo g_ring;
inline volatile RingCmd g_ringCmd = RC_NONE;     // UI -> engine

// ---- สถานะภายในของ engine task ----
struct FiredKey { uint32_t id; uint32_t key; };
inline std::vector<FiredKey> g_fired;
inline Alarm g_cur;
inline uint32_t g_ringStartMs = 0, g_snoozeUntilMs = 0, g_audioRetryMs = 0;

inline bool engFired(uint32_t id, uint32_t key) {
  for (const FiredKey& f : g_fired) if (f.id == id && f.key == key) return true;
  return false;
}
inline void engMarkFired(uint32_t id, uint32_t key) {
  if (engFired(id, key)) return;
  if (g_fired.size() >= 64) g_fired.erase(g_fired.begin(), g_fired.begin() + 32);
  g_fired.push_back({id, key});
}

inline bool engDue(const Alarm& a, const struct tm& t, uint32_t nowSec) {
  if (!a.enabled) return false;
  if (a.days) {
    int bit = (t.tm_wday + 6) % 7;                  // tm_wday: 0=อาทิตย์ -> bit6, จันทร์ -> bit0
    if (!(a.days & (1 << bit))) return false;
  }
  uint32_t as = a.hour * 3600u + a.minute * 60u;
  return nowSec >= as && nowSec < as + ALARM_GRACE_S;
}

inline void engPostAudio() {
  AudioCmd c;
  c.loop = true;
  c.volume = g_cur.volume;
  if (g_cur.sound.length() && g_sdOk) {
    c.type = AC_PLAY_FILE;
    snprintf(c.path, sizeof(c.path), "%s/%s", DIR_ALARM, g_cur.sound.c_str());
  } else {
    c.type = AC_PLAY_BEEP;
  }
  audioPost(c);
}

inline void engStartRing(const Alarm& a) {
  g_cur = a;
  strlcpy(g_ring.label, a.label.c_str(), sizeof(g_ring.label));
  snprintf(g_ring.timeText, sizeof(g_ring.timeText), "%02u:%02u", a.hour, a.minute);
  g_ring.alarmId = a.id;
  g_ringCmd = RC_NONE;
  logI("ALARM", "RING id=%u '%s' %s sound='%s' vol=%u", (unsigned)a.id, a.label.c_str(),
       g_ring.timeText, a.sound.c_str(), (unsigned)a.volume);
  setBacklight(100);                                // ปลุกจอ
  engPostAudio();
  g_ringStartMs = millis();
  g_audioRetryMs = g_ringStartMs;
  g_ring.state = RING_RINGING;
  g_ring.seq = g_ring.seq + 1;
}

inline void engEnd(const char* why, bool snooze) {
  audioStop();
  setBacklight(g_cfg.brightness);
  if (snooze) {
    g_snoozeUntilMs = millis() + (uint32_t)ALARM_SNOOZE_MIN * 60000UL;
    g_ring.state = RING_SNOOZED;
  } else {
    g_ring.state = RING_IDLE;
  }
  g_ring.seq = g_ring.seq + 1;
  logI("ALARM", "%s", why);
}

inline void engTick(bool& firstPass, uint32_t& seenRev) {
  if (!timeIsValid()) return;                       // ยังไม่ได้เวลา NTP
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  uint32_t nowSec = t.tm_hour * 3600u + t.tm_min * 60u + t.tm_sec;
  uint32_t key = (uint32_t)(t.tm_year + 1900) * 1000u + (uint32_t)t.tm_yday;
  if (!alarmsLock(50)) return;

  bool revChanged = (g_alarmsRev != seenRev);
  Alarm fire;
  bool have = false, dirty = false;
  for (Alarm& a : g_alarms) {
    if (!engDue(a, t, nowSec) || engFired(a.id, key)) continue;
    engMarkFired(a.id, key);
    if (revChanged && !firstPass) {                 // เพิ่ง แก้/เพิ่ม ปลุกในช่วงเวลานี้ -> ไม่ให้ดังทันที
      logI("ALARM", "id=%u changed inside its time window - not ringing now", (unsigned)a.id);
      continue;
    }
    bool busy = (g_ring.state == RING_RINGING) || have;
    if (a.days == 0) { a.enabled = false; dirty = true; }     // ปลุกครั้งเดียว: ปิดทันที
    if (busy) { logI("ALARM", "id=%u due but another alarm is ringing - skipped", (unsigned)a.id); continue; }
    fire = a;
    have = true;
  }
  if (dirty) alarmsSaveLocked();
  seenRev = g_alarmsRev;
  alarmsUnlock();
  firstPass = false;
  if (have) engStartRing(fire);
}

inline void alarmTask(void*) {
  esp_task_wdt_add(nullptr);
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  bool firstPass = true;
  uint32_t seenRev = g_alarmsRev, lastTick = 0;
  int bootLow = 0;
  bool bootHeld = false;
  logI("ALARM", "engine started (grace=%d s, snooze=%d min, auto-stop=%d s)",
       (int)ALARM_GRACE_S, (int)ALARM_SNOOZE_MIN, (int)ALARM_AUTOSTOP_S);

  for (;;) {
    esp_task_wdt_reset();
    uint32_t nowMs = millis();

    // ปุ่ม BOOT (ดีบาวซ์ ~150 ms, ทำงานครั้งเดียวต่อการกด)
    if (digitalRead(PIN_BOOT_BTN) == LOW) { if (bootLow < 10) bootLow++; } else { bootLow = 0; bootHeld = false; }
    if (bootLow >= 3 && !bootHeld) {
      bootHeld = true;
      if (g_ring.state == RING_RINGING) engEnd("stopped (BOOT button)", false);
      else if (g_ring.state == RING_SNOOZED) engEnd("snooze cancelled (BOOT button)", false);
    }

    // คำสั่งจากหน้าจอ
    RingCmd rc = g_ringCmd;
    if (rc != RC_NONE) {
      g_ringCmd = RC_NONE;
      if (g_ring.state == RING_RINGING) {
        if (rc == RC_STOP) engEnd("stopped (touch)", false);
        else engEnd("snoozed", true);
      }
    }

    if (g_ring.state == RING_RINGING) {
      if (nowMs - g_ringStartMs > (uint32_t)ALARM_AUTOSTOP_S * 1000UL) {
        engEnd("auto-stopped (nobody dismissed it)", false);
      } else if (!g_audioBusy && nowMs - g_audioRetryMs > 2000) {   // เสียงไม่ดัง -> ส่งคำสั่งซ้ำ
        g_audioRetryMs = nowMs;
        engPostAudio();
      }
    } else if (g_ring.state == RING_SNOOZED) {
      int32_t left = (int32_t)(g_snoozeUntilMs - nowMs);
      g_ring.snoozeLeftS = left > 0 ? (uint32_t)(left / 1000) : 0;
      if (left <= 0) engStartRing(g_cur);
    }

    if (nowMs - lastTick >= 1000) { lastTick = nowMs; engTick(firstPass, seenRev); }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

inline void alarmEngineStart() {
  xTaskCreatePinnedToCore(alarmTask, "alarm", 8192, nullptr, PRIO_ALARM, nullptr, CORE_APP);
}