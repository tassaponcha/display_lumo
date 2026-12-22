#pragma once
// logI = Serial + ไฟล์ /logs/lumo.log (หมุนไฟล์เมื่อเกิน 128 KB), logD = Serial อย่างเดียว
#include <Arduino.h>
#include <stdarg.h>
#include <time.h>
#include "hal/storage.hpp"

#define LOG_FILE      DIR_LOGS "/lumo.log"
#define LOG_FILE_OLD  DIR_LOGS "/lumo.1.log"
#define LOG_MAX_BYTES 131072

inline bool timeIsValid() { return time(nullptr) > 1700000000; }

inline void lumoLogV(const char* tag, bool toFile, const char* fmt, va_list ap) {
  char msg[192];
  vsnprintf(msg, sizeof(msg), fmt, ap);
  Serial.printf("[%s] %s\n", tag, msg);
  if (!toFile || !g_sdOk || !sdLock(200)) return;
  File f = SD_MMC.open(LOG_FILE, FILE_APPEND);
  if (f) {
    char ts[24];
    if (timeIsValid()) {
      time_t now = time(nullptr); struct tm ti; localtime_r(&now, &ti);
      strftime(ts, sizeof(ts), "%m-%d %H:%M:%S", &ti);
    } else snprintf(ts, sizeof(ts), "+%lus", (unsigned long)(millis() / 1000));
    f.printf("%s [%s] %s\n", ts, tag, msg);
    size_t sz = f.size();
    f.close();
    if (sz > LOG_MAX_BYTES) { SD_MMC.remove(LOG_FILE_OLD); SD_MMC.rename(LOG_FILE, LOG_FILE_OLD); }
  }
  sdUnlock();
}

inline void logI(const char* tag, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
inline void logI(const char* tag, const char* fmt, ...) {
  va_list ap; va_start(ap, fmt); lumoLogV(tag, true, fmt, ap); va_end(ap);
}
inline void logD(const char* tag, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
inline void logD(const char* tag, const char* fmt, ...) {
  va_list ap; va_start(ap, fmt); lumoLogV(tag, false, fmt, ap); va_end(ap);
}