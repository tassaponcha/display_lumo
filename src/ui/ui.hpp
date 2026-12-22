#pragma once
// UI: status bar (อยู่บน layer_top ทุกหน้า), หน้า Home, หน้า Font Test (ซ่อน — กดค้างที่นาฬิกา)
// เรียกจาก UI task เท่านั้น
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>
#include "app_config.h"
#include "theme.h"
#include "hal/storage.hpp"
#include "hal/network.hpp"

struct UiRefs {
  lv_obj_t *scrHome = nullptr, *scrFont = nullptr;
  lv_obj_t *barTime = nullptr, *sdBox = nullptr, *sdLbl = nullptr;
  lv_obj_t *wifiBars[4] = {};
  lv_obj_t *dots[2] = {};
  lv_obj_t *clock = nullptr, *date = nullptr;
  lv_obj_t *valWifi = nullptr, *valIp = nullptr, *valWeb = nullptr, *valSd = nullptr;
};
inline UiRefs ui;

inline void uiSetText(lv_obj_t* l, const char* t) {
  if (strcmp(lv_label_get_text(l), t) != 0) lv_label_set_text(l, t);
}

inline void uiSetPageDot(int idx) {
  for (int i = 0; i < 2; i++) lv_obj_set_style_bg_color(ui.dots[i], i == idx ? COL_CYAN : COL_BORDER, 0);
}

inline void uiBuildStatusBar() {
  lv_obj_t* top = lv_layer_top();
  lv_obj_remove_flag(top, LV_OBJ_FLAG_CLICKABLE);   // ไม่ให้ layer บนกินทัช

  lv_obj_t* bar = lv_obj_create(top);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, SCREEN_W, STATUSBAR_H_PX);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, COL_BG, 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(bar, 1, 0);
  lv_obj_set_style_border_color(bar, COL_BORDER, 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_remove_flag(bar, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));

  ui.barTime = lv_label_create(bar);
  lv_label_set_text(ui.barTime, "--:--");
  themeLabel(ui.barTime, COL_TEXT, FONT_MD);
  lv_obj_align(ui.barTime, LV_ALIGN_LEFT_MID, SP_2, 0);

  for (int i = 0; i < 2; i++) {                      // จุดบอกหน้า
    lv_obj_t* d = lv_obj_create(bar);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 6, 6);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(d, LV_ALIGN_CENTER, i == 0 ? -6 : 6, 0);
    ui.dots[i] = d;
  }
  uiSetPageDot(0);

  lv_obj_t* wb = lv_obj_create(bar);                 // ไอคอน Wi-Fi = 4 แท่งสัญญาณ
  lv_obj_remove_style_all(wb);
  lv_obj_set_size(wb, 19, 14);
  lv_obj_align(wb, LV_ALIGN_RIGHT_MID, -SP_2, 0);
  lv_obj_remove_flag(wb, LV_OBJ_FLAG_CLICKABLE);
  for (int i = 0; i < 4; i++) {
    lv_obj_t* b = lv_obj_create(wb);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 3, 4 + 3 * i);
    lv_obj_set_style_radius(b, 1, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, COL_BORDER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, i * 5, 0);
    ui.wifiBars[i] = b;
  }

  ui.sdBox = lv_obj_create(bar);                     // ไอคอน SD
  lv_obj_remove_style_all(ui.sdBox);
  lv_obj_set_size(ui.sdBox, 24, 15);
  lv_obj_set_style_radius(ui.sdBox, 3, 0);
  lv_obj_set_style_border_width(ui.sdBox, 1, 0);
  lv_obj_remove_flag(ui.sdBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(ui.sdBox, LV_ALIGN_RIGHT_MID, -SP_2 - 19 - SP_3, 0);
  ui.sdLbl = lv_label_create(ui.sdBox);
  lv_label_set_text(ui.sdLbl, "SD");
  lv_obj_set_style_text_font(ui.sdLbl, FONT_SM, 0);
  lv_obj_center(ui.sdLbl);
}

inline lv_obj_t* uiMakeRow(lv_obj_t* parent, int y, const char* name, const lv_font_t* valFont, lv_obj_t** outVal) {
  lv_obj_t* row = lv_obj_create(parent);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, lv_pct(100), 24);
  lv_obj_set_pos(row, 0, y);
  lv_obj_remove_flag(row, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_t* n = lv_label_create(row);
  lv_label_set_text(n, name);
  themeLabel(n, COL_TEXT2, FONT_SM);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t* v = lv_label_create(row);
  lv_label_set_text(v, "-");
  themeLabel(v, COL_TEXT, valFont);
  lv_obj_set_width(v, 190);
  lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
  *outVal = v;
  return row;
}

static void uiOnClockLong(lv_event_t*) {
  lv_screen_load_anim(ui.scrFont, LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
}
static void uiOnFontBack(lv_event_t*) {
  lv_screen_load_anim(ui.scrHome, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
}

inline void uiBuildHome() {
  ui.scrHome = lv_obj_create(nullptr);
  themeScreen(ui.scrHome);

  lv_obj_t* cb = lv_obj_create(ui.scrHome);          // กล่องนาฬิกา (กดค้าง = Font Test)
  lv_obj_remove_style_all(cb);
  lv_obj_set_size(cb, 296, 80);
  lv_obj_set_pos(cb, 12, STATUSBAR_H_PX + 2);
  lv_obj_remove_flag(cb, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(cb, uiOnClockLong, LV_EVENT_LONG_PRESSED, nullptr);

  ui.clock = lv_label_create(cb);
  lv_label_set_text(ui.clock, "--:--");
  themeLabel(ui.clock, COL_CYAN, FONT_CLOCK);
  lv_obj_align(ui.clock, LV_ALIGN_TOP_MID, 0, 0);

  ui.date = lv_label_create(cb);
  lv_label_set_text(ui.date, "Waiting for time sync...");
  themeLabel(ui.date, COL_TEXT2, FONT_MD);
  lv_obj_align(ui.date, LV_ALIGN_BOTTOM_MID, 0, 0);

  lv_obj_t* card = lv_obj_create(ui.scrHome);
  themeCard(card);
  lv_obj_set_size(card, 296, SCREEN_H - (STATUSBAR_H_PX + 88) - 8);
  lv_obj_set_pos(card, 12, STATUSBAR_H_PX + 88);
  uiMakeRow(card, 0,  "Wi-Fi", FONT_TH, &ui.valWifi);   // SSID อาจเป็นภาษาไทย
  uiMakeRow(card, 24, "IP",    FONT_MD, &ui.valIp);
  uiMakeRow(card, 48, "Web",   FONT_MD, &ui.valWeb);
  uiMakeRow(card, 72, "SD",    FONT_MD, &ui.valSd);
}

inline void uiBuildFontTest() {
  ui.scrFont = lv_obj_create(nullptr);
  themeScreen(ui.scrFont);

  lv_obj_t* t = lv_label_create(ui.scrFont);
  lv_label_set_text(t, "Font Test");
  themeLabel(t, COL_CYAN, FONT_LG);
  lv_obj_set_pos(t, 12, STATUSBAR_H_PX + 12);

  lv_obj_t* back = themeButtonPrimary(ui.scrFont, "Back", 90, BTN_H);
  lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -12, STATUSBAR_H_PX + 4);
  lv_obj_add_event_cb(back, uiOnFontBack, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* card = lv_obj_create(ui.scrFont);
  themeCard(card);
  lv_obj_set_size(card, 296, SCREEN_H - (STATUSBAR_H_PX + 52) - 8);
  lv_obj_set_pos(card, 12, STATUSBAR_H_PX + 52);
  lv_obj_add_flag(card, LV_OBJ_FLAG_SCROLLABLE);     // เลื่อนแนวตั้งได้
  lv_obj_set_scroll_dir(card, LV_DIR_VER);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 6, 0);

  const char* cap = "NotoSansThai Medium 18 px";
  const char* lines[] = {
    "ก็ ก้า น้ำ ปั้น ผึ้ง กิ่ง ผู้",
    "เจ้า ป่า ชื่อ คู่ ญ ฐ",
    "ทำงาน โรงเรียน สวัสดีครับ",
    "ABC abc 0123456789 : . - /",
  };
  lv_obj_t* c = lv_label_create(card);
  lv_label_set_text(c, cap);
  themeLabel(c, COL_TEXT2, FONT_SM);
  for (const char* s : lines) {
    lv_obj_t* l = lv_label_create(card);
    lv_label_set_text(l, s);
    themeLabel(l, COL_TEXT, FONT_TH);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  }
}

// LED สถานะ: เหลือง = Wi-Fi มีปัญหา/โหมด Setup, ดับ = ปกติ (ปิดได้ใน config)
inline void uiUpdateLed() {
  static int last = -1;
  int want = 0;
  if (g_cfg.led_enabled) {
    WifiState w = g_net.wifi;
    if (w == WS_RETRY || w == WS_AP_SETUP) want = 1;
  }
  if (want == last) return;
  last = want;
  if (want) rgbLedWrite(PIN_BOARD_LED, 30, 18, 0); else rgbLedWrite(PIN_BOARD_LED, 0, 0, 0);
}

static void uiTick(lv_timer_t*) {
  static const char* wd[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  static const char* mo[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  char b[48];
  bool valid = timeIsValid();
  time_t now = time(nullptr); struct tm ti; localtime_r(&now, &ti);

  if (valid) snprintf(b, sizeof(b), "%02d:%02d", ti.tm_hour, ti.tm_min); else strcpy(b, "--:--");
  uiSetText(ui.barTime, b);
  uiSetText(ui.clock, b);
  if (valid) snprintf(b, sizeof(b), "%s %d %s %d", wd[ti.tm_wday], ti.tm_mday, mo[ti.tm_mon], 1900 + ti.tm_year);
  else strcpy(b, "Waiting for time sync...");
  uiSetText(ui.date, b);

  WifiState ws = g_net.wifi;
  const char* wtxt = "Starting..."; lv_color_t wcol = COL_TEXT2;
  const char* ip = "-"; const char* web = "-";
  int level = 0; lv_color_t onCol = COL_CYAN;
  switch (ws) {
    case WS_CONNECTED: {
      wtxt = g_net.ssid; wcol = COL_TEXT; ip = g_net.ip; web = MDNS_HOSTNAME ".local";
      int r = g_net.rssi;
      level = r > -55 ? 4 : r > -65 ? 3 : r > -75 ? 2 : 1;
    } break;
    case WS_CONNECTING: wtxt = "Connecting..."; wcol = COL_WARN; level = 1; onCol = COL_WARN; break;
    case WS_RETRY:      wtxt = "Reconnecting..."; wcol = COL_WARN; level = 1; onCol = COL_WARN; break;
    case WS_AP_SETUP:   wtxt = "Join Lumo-Setup"; wcol = COL_WARN; web = "192.168.4.1"; level = 4; onCol = COL_WARN; break;
    default: break;
  }
  uiSetText(ui.valWifi, wtxt); lv_obj_set_style_text_color(ui.valWifi, wcol, 0);
  uiSetText(ui.valIp, ip);
  uiSetText(ui.valWeb, web);
  uiSetText(ui.valSd, g_sdOk ? (g_sd1bit ? "OK (1-bit)" : "OK") : "Not found - using defaults");
  lv_obj_set_style_text_color(ui.valSd, g_sdOk ? COL_OK : COL_DANGER, 0);

  static int lastLevel = -1; static uint32_t lastCol = 0; static int lastSd = -1;
  uint32_t colKey = lv_color_to_u32(onCol);
  if (level != lastLevel || colKey != lastCol) {
    lastLevel = level; lastCol = colKey;
    for (int i = 0; i < 4; i++) lv_obj_set_style_bg_color(ui.wifiBars[i], i < level ? onCol : COL_BORDER, 0);
  }
  if ((int)g_sdOk != lastSd) {
    lastSd = (int)g_sdOk;
    lv_color_t c = g_sdOk ? COL_OK : COL_DANGER;
    lv_obj_set_style_border_color(ui.sdBox, c, 0);
    lv_obj_set_style_text_color(ui.sdLbl, c, 0);
  }
  uiUpdateLed();
}

inline void uiInit() {
  uiBuildStatusBar();
  uiBuildHome();
  uiBuildFontTest();
  lv_screen_load(ui.scrHome);
  lv_timer_create(uiTick, 500, nullptr);
  uiTick(nullptr);
}