#pragma once
// คิวคำสั่งเสียง: เว็บ/ตัวตั้งปลุก ส่งคำสั่งมา, audio task เป็นผู้รับ
#include <Arduino.h>

enum AudioCmdType : uint8_t { AC_PLAY_FILE, AC_PLAY_BEEP, AC_STOP };

struct AudioCmd {
  AudioCmdType type = AC_STOP;
  char path[96] = "";     // เช่น /alarm/morning.mp3
  uint8_t volume = 70;    // 0-100
  bool loop = false;
};

inline QueueHandle_t g_audioQ = nullptr;           // audioEngineStart() สร้าง
inline volatile bool g_audioReady = false;         // true เมื่อ audio task พร้อมรับคำสั่ง
inline volatile bool g_audioBusy = false;          // true ระหว่างกำลังเล่น
inline volatile uint32_t g_audioStopSeq = 0;       // เพิ่มทุกครั้งที่สั่ง STOP (หยุดได้ทันทีแม้คิวเต็ม)

inline bool audioPost(const AudioCmd& c) {
  if (c.type == AC_STOP) g_audioStopSeq = g_audioStopSeq + 1;
  if (!g_audioQ || !g_audioReady) return false;
  return xQueueSend(g_audioQ, &c, 0) == pdTRUE;
}

inline void audioStop() {
  AudioCmd c;
  c.type = AC_STOP;
  audioPost(c);
}