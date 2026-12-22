#pragma once
// เสียงผ่าน ES8311 (I2C 0x18) + I2S + amp enable (IO1 active LOW)
// ต้องเรียก initAudio() หลัง initHAL() เพราะใช้บัส I2C ที่ LovyanGFX เปิดไว้ให้ touch
// ต้องใช้ Arduino-ESP32 core 3.x (ESP-IDF 5)
#include <Arduino.h>
#include <math.h>
#include <LovyanGFX.hpp>
#include "driver/i2s_std.h"
#include "app_config.h"

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_DAC_VOLUME  0xBF   // 0xBF = 0 dB, 0xFF = +32 dB (ระวังเสียงแตก)
#define AUDIO_AMPLITUDE   9000   // 0..32767

inline i2s_chan_handle_t g_i2s_tx = nullptr;
inline bool g_audio_ok = false;

inline bool es_write(uint8_t reg, uint8_t val) {
  auto r = lgfx::i2c::writeRegister8(I2C_NUM_0, I2C_ADDR_ES8311, reg, val, 0, I2C_FREQ_HZ);
  return r.has_value();
}

inline int es_read(uint8_t reg) {
  auto r = lgfx::i2c::readRegister8(I2C_NUM_0, I2C_ADDR_ES8311, reg, I2C_FREQ_HZ);
  return r.has_value() ? (int)r.value() : -1;
}

inline void amp(bool on) {
  digitalWrite(PIN_AMP_EN, on ? AMP_EN_ACTIVE : !AMP_EN_ACTIVE);
}

// ตั้งค่า ES8311: slave, MCLK = 256*fs จากขา MCLK, I2S 16 บิต, เปิดเฉพาะ DAC
inline bool es8311_init() {
  int id = es_read(0xFD);  // chip ID ควรเป็น 0x83
  Serial.printf("ES8311 chip id reg 0xFD = 0x%02X (expect 0x83)\n", id);
  if (id < 0) return false;

  es_write(0x00, 0x1F); delay(20);
  es_write(0x00, 0x00);
  es_write(0x00, 0x80);          // power on, slave mode
  es_write(0x44, 0x08);
  es_write(0x01, 0x3F);          // เปิดคล็อกทั้งหมด, MCLK จากขา
  es_write(0x02, 0x00);          // pre_div=1, pre_multi=1
  es_write(0x03, 0x10);          // ADC OSR
  es_write(0x04, 0x10);          // DAC OSR
  es_write(0x05, 0x00);          // adc_div=1, dac_div=1
  es_write(0x06, 0x03);          // BCLK div = 4
  es_write(0x07, 0x00);          // LRCK high
  es_write(0x08, 0xFF);          // LRCK low (256 รอบ MCLK ต่อเฟรม)
  es_write(0x09, 0x0C);          // DAC: I2S 16 บิต, ไม่ mute
  es_write(0x0A, 0x0C);          // ADC: I2S 16 บิต
  es_write(0x0B, 0x00);
  es_write(0x0C, 0x00);
  es_write(0x0D, 0x01);          // เปิดวงจรอนาล็อก
  es_write(0x0E, 0x02);
  es_write(0x10, 0x1F);
  es_write(0x11, 0x7F);
  es_write(0x12, 0x00);          // เปิด DAC
  es_write(0x13, 0x10);          // เปิด output driver
  es_write(0x14, 0x1A);
  es_write(0x15, 0x40);
  es_write(0x16, 0x24);
  es_write(0x17, 0xBF);
  es_write(0x1B, 0x0A);
  es_write(0x1C, 0x6A);
  es_write(0x31, 0x00);          // un-mute DAC
  es_write(0x32, AUDIO_DAC_VOLUME);
  es_write(0x37, 0x08);
  es_write(0x45, 0x00);
  return true;
}

inline bool i2s_setup() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  if (i2s_new_channel(&chan_cfg, &g_i2s_tx, nullptr) != ESP_OK) return false;

  i2s_std_config_t std_cfg = {};
  std_cfg.clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE);
  std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  std_cfg.gpio_cfg.mclk = (gpio_num_t)PIN_I2S_MCLK;
  std_cfg.gpio_cfg.bclk = (gpio_num_t)PIN_I2S_BCLK;
  std_cfg.gpio_cfg.ws   = (gpio_num_t)PIN_I2S_LRCK;
  std_cfg.gpio_cfg.dout = (gpio_num_t)PIN_I2S_DOUT;
  std_cfg.gpio_cfg.din  = I2S_GPIO_UNUSED;
  return i2s_channel_init_std_mode(g_i2s_tx, &std_cfg) == ESP_OK;
}

inline void initAudio() {
  pinMode(PIN_AMP_EN, OUTPUT);
  amp(false);                    // ปิด amp ไว้ก่อน กันเสียงป๊อปตอนบูต

  if (!i2s_setup()) {
    Serial.println("Audio: I2S init FAILED");
    return;
  }
  // codec ต้องมี MCLK ระหว่างตั้งค่า ให้เปิด I2S ชั่วคราว
  i2s_channel_enable(g_i2s_tx);
  delay(30);
  bool ok = es8311_init();
  i2s_channel_disable(g_i2s_tx);

  g_audio_ok = ok;
  Serial.println(ok ? "Audio: ES8311 + I2S ready" : "Audio: ES8311 not responding (check I2C)");
}

// ---------- เล่นเสียง ----------
inline void audioBegin() {
  if (!g_audio_ok) return;
  i2s_channel_enable(g_i2s_tx);
  delay(20);                     // ให้ codec จับ MCLK
  amp(true);
  delay(10);
}

inline void audioEnd() {
  if (!g_audio_ok) return;
  delay(10);
  amp(false);
  i2s_channel_disable(g_i2s_tx);
}

inline void audioTone(float freq_hz, uint32_t ms) {
  if (!g_audio_ok) return;
  const int FRAMES = 128;
  int16_t buf[FRAMES * 2];
  uint32_t total = (uint32_t)AUDIO_SAMPLE_RATE * ms / 1000;
  uint32_t n = 0;
  float phase = 0, step = 2.0f * (float)M_PI * freq_hz / AUDIO_SAMPLE_RATE;
  while (n < total) {
    int chunk = (total - n < FRAMES) ? (int)(total - n) : FRAMES;
    for (int i = 0; i < chunk; i++) {
      // fade in/out 5 ms กันเสียงแตกตอนเริ่ม/จบ
      uint32_t pos = n + i;
      uint32_t fade = AUDIO_SAMPLE_RATE / 200;
      float env = 1.0f;
      if (pos < fade) env = (float)pos / fade;
      else if (total - pos < fade) env = (float)(total - pos) / fade;
      int16_t s = (int16_t)(sinf(phase) * AUDIO_AMPLITUDE * env);
      buf[i * 2] = s;
      buf[i * 2 + 1] = s;
      phase += step;
    }
    size_t written = 0;
    i2s_channel_write(g_i2s_tx, buf, chunk * 4, &written, 1000);
    n += chunk;
  }
}

inline void audioSilence(uint32_t ms) {
  if (!g_audio_ok) return;
  const int FRAMES = 128;
  int16_t buf[FRAMES * 2] = {0};
  uint32_t total = (uint32_t)AUDIO_SAMPLE_RATE * ms / 1000;
  for (uint32_t n = 0; n < total; n += FRAMES) {
    size_t written = 0;
    i2s_channel_write(g_i2s_tx, buf, FRAMES * 4, &written, 1000);
  }
}

inline void playClickSound() {
  audioBegin();
  audioTone(1800, 30);
  audioSilence(20);
  audioEnd();
}

inline void playSuccessSound() {
  audioBegin();
  audioTone(1200, 80);
  audioSilence(50);
  audioTone(2400, 120);
  audioSilence(30);
  audioEnd();
}