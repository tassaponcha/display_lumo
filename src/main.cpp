#include <Arduino.h>
#include <lvgl.h>
#include "esp_task_wdt.h"
#include "app_config.h"
#include "theme.h"
#include "hal/hal.hpp"
#include "hal/backlight.hpp"
#include "hal/storage.hpp"
#include "hal/log.hpp"
#include "hal/alarms.hpp"
#include "hal/audio.hpp"
#include "hal/audio_engine.hpp"
#include "hal/alarm_engine.hpp"
#include "hal/network.hpp"
#include "ui/ui.hpp"
#include "ui/ringing.hpp"

LumoGFX lcd;

static uint8_t* buf1 = nullptr;
static uint8_t* buf2 = nullptr;
static TaskHandle_t h_ui = nullptr, h_net = nullptr;

// ---- LVGL port (เรียกจาก UI task เท่านั้น) ----
static void disp_flush(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);
  lcd.startWrite();
  lcd.setAddrWindow(area->x1, area->y1, w, h);
  lcd.writePixelsDMA((lgfx::rgb565_t*)px_map, w * h);
  lcd.endWrite();
  lv_display_flush_ready(disp);
}

// getTouch() ใส่ rotation ให้แล้ว (offset_rotation ตั้งใน hal.hpp) — ส่งค่าตรงๆ ห้ามสลับแกนซ้ำ
static void touchpad_read(lv_indev_t*, lv_indev_data_t* data) {
  int32_t x, y;
  if (lcd.getTouch(&x, &y)) {
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

static void lvglInit() {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });

  size_t bufBytes = (size_t)SCREEN_W * LV_BUF_LINES * 2;   // RGB565 = 2 ไบต์/พิกเซล
  buf1 = (uint8_t*)heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  buf2 = (uint8_t*)heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!buf1 || !buf2) {
    Serial.println("[LVGL] draw buffer alloc FAILED");
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
  }

  lv_display_t* disp = lv_display_create(SCREEN_W, SCREEN_H);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(disp, disp_flush);
  lv_display_set_buffers(disp, buf1, buf2, bufBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touchpad_read);

  Serial.printf("[LVGL] LV_COLOR_DEPTH=%d, buf=2 x %u bytes\n", (int)LV_COLOR_DEPTH, (unsigned)bufBytes);
}

static void uiTask(void*) {
  esp_task_wdt_add(nullptr);
  lvglInit();
  uiInit();
  ringingInit();                                   // overlay หน้าจอปลุก
  for (;;) {
    uint32_t d = lv_timer_handler();
    esp_task_wdt_reset();
    if (d < 5) d = 5; else if (d > 30) d = 30;     // >= ~33 FPS
    vTaskDelay(pdMS_TO_TICKS(d));
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.printf("\n===== %s %s (Phase 2C) =====\n", FW_NAME, FW_VERSION);
  Serial.printf("[SYS] heap=%u psram=%u\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = WDT_TIMEOUT_S * 1000;
  wdt.idle_core_mask = 0;
  wdt.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);

  initHAL();
  setBacklight(100);
  lcd.fillScreen(0x0000);                         // splash ก่อน LVGL เริ่ม
  lcd.setTextColor(0x07FF, 0x0000);
  lcd.drawString("Lumo", 20, 20, &fonts::Font4);
  lcd.drawString("mounting SD...", 20, 60, &fonts::Font2);

  storageInit();
  if (g_sdOk) {
    if (!configLoad()) { logD("CFG", "config.json missing/invalid -> writing defaults"); configSave(); }
  }
  secretsLoad();
  alarmsInit();
  initAudio();                                    // ตั้งค่า ES8311 ผ่าน I2C ก่อนมี task อื่นใช้บัสร่วม (touch)
  setBacklight(g_cfg.brightness);
  logI("BOOT", "%s %s sd=%d wifiCreds=%d brightness=%u alarms=%u audio=%d", FW_NAME, FW_VERSION, (int)g_sdOk,
       (int)(g_secrets.wifi_ssid.length() > 0), (unsigned)g_cfg.brightness, (unsigned)g_alarms.size(), (int)g_audio_ok);

  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, PRIO_NET, &h_net, CORE_NET);
  xTaskCreatePinnedToCore(uiTask, "ui", 16384, nullptr, PRIO_UI, &h_ui, CORE_APP);
  audioEngineStart();
  alarmEngineStart();
}

void loop() {
  delay(10000);
  Serial.printf("[MEM] heap=%u (min %u) psram=%u | stack free: ui=%u net=%u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram(),
                h_ui ? (unsigned)uxTaskGetStackHighWaterMark(h_ui) : 0,
                h_net ? (unsigned)uxTaskGetStackHighWaterMark(h_net) : 0);
}