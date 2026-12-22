#pragma once
#include <Arduino.h>
#include "app_config.h"

// initHAL() ผูก PWM ไว้แล้ว ที่นี่แค่ตั้งความสว่าง 0-100 %
inline void setBacklight(uint8_t pct) {
  if (pct > 100) pct = 100;
  uint32_t duty = (((1u << BL_PWM_BITS) - 1) * pct) / 100;
  ledcWrite(PIN_LCD_BL, duty);
}