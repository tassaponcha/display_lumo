#pragma once
// ตัดข้อความ UTF-8 ที่ขอบ "cluster" ภาษาไทย (ไม่ตัดกลางพยัญชนะ+สระ+วรรณยุกต์)
#include <Arduino.h>

inline uint32_t utf8Next(const char* s, size_t& i) {
  uint8_t c = (uint8_t)s[i];
  uint32_t cp; int n;
  if (c < 0x80)           { cp = c;        n = 1; }
  else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
  else if ((c >> 4) == 14){ cp = c & 0x0F; n = 3; }
  else if ((c >> 3) == 30){ cp = c & 0x07; n = 4; }
  else                    { i++; return 0xFFFD; }
  i++;
  for (int k = 1; k < n; k++) {
    uint8_t d = (uint8_t)s[i];
    if ((d & 0xC0) != 0x80) return 0xFFFD;     // ข้อมูลเสีย: ไม่เดินเลยจุดจบสตริง
    cp = (cp << 6) | (d & 0x3F);
    i++;
  }
  return cp;
}

inline size_t utf8Prev(const char* s, size_t i) {
  if (i == 0) return 0;
  do { i--; } while (i > 0 && (((uint8_t)s[i]) & 0xC0) == 0x80);
  return i;
}

// สระบน/ล่าง และวรรณยุกต์/เครื่องหมาย ที่ต้องติดกับตัวอักษรก่อนหน้า
inline bool thaiIsCombining(uint32_t cp) {
  return cp == 0x0E31 || (cp >= 0x0E34 && cp <= 0x0E3A) || (cp >= 0x0E47 && cp <= 0x0E4E);
}
// สระหน้า (เ แ โ ใ ไ) ต้องตามด้วยพยัญชนะ
inline bool thaiIsLeadingVowel(uint32_t cp) { return cp >= 0x0E40 && cp <= 0x0E44; }

// คัดลอก src -> dst ไม่เกิน maxCp ตัวอักษร (code point) ถ้ายาวกว่านั้นตัดที่ขอบ cluster แล้วต่อ "..."
inline void truncateThai(const char* src, char* dst, size_t dstSize, int maxCp) {
  if (dstSize == 0) return;
  size_t i = 0; int n = 0;
  while (src[i] && n < maxCp) { utf8Next(src, i); n++; }
  bool cut = src[i] != 0;
  if (cut) {
    while (i > 0) {
      size_t j = i;
      uint32_t here = utf8Next(src, j);              // ตัวที่จะถูกตัดทิ้ง
      size_t p = utf8Prev(src, i);
      size_t q = p;
      uint32_t prev = utf8Next(src, q);              // ตัวสุดท้ายที่จะเก็บไว้
      if (thaiIsCombining(here) || thaiIsLeadingVowel(prev)) i = p; else break;
    }
  }
  size_t room = dstSize - 1 - (cut ? 3 : 0);
  if (i > room) {                                    // กันบัฟเฟอร์เล็กเกินไป
    i = room;
    while (i > 0 && (((uint8_t)src[i]) & 0xC0) == 0x80) i--;
  }
  memcpy(dst, src, i);
  if (cut) { memcpy(dst + i, "...", 3); i += 3; }
  dst[i] = 0;
}