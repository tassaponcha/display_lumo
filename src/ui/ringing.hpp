#pragma once
// หน้าจอปลุก: overlay เต็มจอบน lv_layer_sys() (ทับ status bar ด้วย) — เรียก ringingInit() ใน UI task หลัง uiInit()
#include <Arduino.h>
#include <lvgl.h>
#include "app_config.h"
#include "hal/alarm_engine.hpp"
#include "ui/thai_text.hpp"

LV_FONT_DECLARE(NotoSansThai_18);

#define RG_BX 18          // ตำแหน่ง/ขนาดปุ่ม STOP (วงแหวนขยายออกจากกรอบนี้)
#define RG_BY 108
#define RG_BW 180
#define RG_BH 100
#define RG_PULSE 14

inline lv_obj_t *g_rgRoot = nullptr, *g_rgRing = nullptr, *g_rgTime = nullptr, *g_rgName = nullptr;
inline uint32_t g_rgSeen = 0;

inline void rgOnStop(lv_event_t*)   { g_ringCmd = RC_STOP; }
inline void rgOnSnooze(lv_event_t*) { g_ringCmd = RC_SNOOZE; }

inline void rgAnim(void* var, int32_t v) {
  lv_obj_t* o = (lv_obj_t*)var;
  lv_obj_set_pos(o, RG_BX - v, RG_BY - v);
  lv_obj_set_size(o, RG_BW + 2 * v, RG_BH + 2 * v);
  lv_obj_set_style_border_opa(o, (lv_opa_t)(230 * (RG_PULSE - v) / RG_PULSE), 0);
}

inline void rgPoll(lv_timer_t*) {
  uint32_t s = g_ring.seq;
  if (s == g_rgSeen) return;
  g_rgSeen = s;
  if (g_ring.state == RING_RINGING) {
    char buf[128];
    truncateThai(g_ring.label, buf, sizeof(buf), 24);          // ตัดที่ขอบ cluster
    lv_label_set_text(g_rgName, buf);
    lv_label_set_text(g_rgTime, g_ring.timeText);
    lv_obj_remove_flag(g_rgRoot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_rgRoot);
    lv_anim_delete(g_rgRing, rgAnim);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_rgRing);
    lv_anim_set_exec_cb(&a, rgAnim);
    lv_anim_set_values(&a, 0, RG_PULSE);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
  } else {
    lv_anim_delete(g_rgRing, rgAnim);
    lv_obj_add_flag(g_rgRoot, LV_OBJ_FLAG_HIDDEN);
  }
}

inline void ringingInit() {
  const lv_color_t deep  = lv_color_hex(0x0A3D62);
  const lv_color_t cyan  = lv_color_hex(0x00D4FF);
  const lv_color_t blue  = lv_color_hex(0x1E90FF);
  const lv_color_t text  = lv_color_hex(0xE8F4FF);
  const lv_color_t text2 = lv_color_hex(0x7F9BB3);
  const lv_color_t ink   = lv_color_hex(0x05070A);

  g_rgRoot = lv_obj_create(lv_layer_sys());
  lv_obj_remove_style_all(g_rgRoot);
  lv_obj_set_size(g_rgRoot, SCREEN_W, SCREEN_H);
  lv_obj_set_pos(g_rgRoot, 0, 0);
  lv_obj_set_style_bg_color(g_rgRoot, deep, 0);
  lv_obj_set_style_bg_opa(g_rgRoot, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_rgRoot, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_rgRoot, LV_OBJ_FLAG_HIDDEN);

  // เวลาปลุก + ชื่อ
  g_rgTime = lv_label_create(g_rgRoot);
  lv_obj_set_style_text_font(g_rgTime, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(g_rgTime, text, 0);
  lv_label_set_text(g_rgTime, "--:--");
  lv_obj_align(g_rgTime, LV_ALIGN_TOP_MID, 0, 6);

  g_rgName = lv_label_create(g_rgRoot);
  lv_obj_set_width(g_rgName, 300);
  lv_label_set_long_mode(g_rgName, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(g_rgName, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(g_rgName, &NotoSansThai_18, 0);
  lv_obj_set_style_text_color(g_rgName, cyan, 0);
  lv_label_set_text(g_rgName, "");
  lv_obj_align(g_rgName, LV_ALIGN_TOP_MID, 0, 62);

  // วงแหวนเต้น (สร้างก่อนปุ่ม เพื่อให้อยู่ข้างหลัง และไม่รับการสัมผัส)
  g_rgRing = lv_obj_create(g_rgRoot);
  lv_obj_remove_style_all(g_rgRing);
  lv_obj_set_style_bg_opa(g_rgRing, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(g_rgRing, 4, 0);
  lv_obj_set_style_border_color(g_rgRing, cyan, 0);
  lv_obj_set_style_radius(g_rgRing, 36, 0);
  lv_obj_remove_flag(g_rgRing, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(g_rgRing, LV_OBJ_FLAG_SCROLLABLE);
  rgAnim(g_rgRing, 0);

  // ปุ่ม STOP ใหญ่
  lv_obj_t* stop = lv_button_create(g_rgRoot);
  lv_obj_remove_style_all(stop);
  lv_obj_set_pos(stop, RG_BX, RG_BY);
  lv_obj_set_size(stop, RG_BW, RG_BH);
  lv_obj_set_style_radius(stop, 28, 0);
  lv_obj_set_style_bg_color(stop, cyan, 0);
  lv_obj_set_style_bg_grad_color(stop, blue, 0);
  lv_obj_set_style_bg_grad_dir(stop, LV_GRAD_DIR_HOR, 0);
  lv_obj_set_style_bg_opa(stop, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(stop, text, LV_STATE_PRESSED);
  lv_obj_set_style_bg_grad_color(stop, cyan, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(stop, 24, 0);
  lv_obj_set_style_shadow_color(stop, cyan, 0);
  lv_obj_set_style_shadow_opa(stop, LV_OPA_40, 0);
  lv_obj_add_event_cb(stop, rgOnStop, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* sl = lv_label_create(stop);
  lv_obj_set_style_text_font(sl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(sl, ink, 0);
  lv_label_set_text(sl, "STOP");
  lv_obj_center(sl);

  // ปุ่ม Snooze
  lv_obj_t* snz = lv_button_create(g_rgRoot);
  lv_obj_remove_style_all(snz);
  lv_obj_set_pos(snz, 214, 127);
  lv_obj_set_size(snz, 98, 56);
  lv_obj_set_style_radius(snz, 12, 0);
  lv_obj_set_style_bg_color(snz, lv_color_hex(0x101A24), 0);
  lv_obj_set_style_bg_opa(snz, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(snz, lv_color_hex(0x1B2A3A), LV_STATE_PRESSED);
  lv_obj_set_style_border_width(snz, 2, 0);
  lv_obj_set_style_border_color(snz, cyan, 0);
  lv_obj_add_event_cb(snz, rgOnSnooze, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* zl = lv_label_create(snz);
  lv_obj_set_style_text_font(zl, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(zl, text, 0);
  lv_label_set_text(zl, "Snooze");
  lv_obj_center(zl);

  lv_obj_t* hint = lv_label_create(g_rgRoot);
  lv_obj_set_width(hint, 98);
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(hint, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(hint, text2, 0);
  lv_label_set_text_fmt(hint, "%d min\nBOOT = stop", (int)ALARM_SNOOZE_MIN);
  lv_obj_set_pos(hint, 214, 190);

  g_rgSeen = g_ring.seq;
  lv_timer_create(rgPoll, 100, nullptr);
}