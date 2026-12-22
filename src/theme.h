#pragma once
// ธีม "Black & Blue" — สี ขนาด ระยะ ฟอนต์ ทั้งหมดอยู่ที่นี่ที่เดียว
#include <lvgl.h>
LV_FONT_DECLARE(NotoSansThai_18);

#define COL_BG       lv_color_hex(0x05070A)
#define COL_SURFACE  lv_color_hex(0x0B1118)
#define COL_RAISED   lv_color_hex(0x101A24)
#define COL_BORDER   lv_color_hex(0x1B2A3A)
#define COL_CYAN     lv_color_hex(0x00D4FF)
#define COL_BLUE     lv_color_hex(0x1E90FF)
#define COL_DEEP     lv_color_hex(0x0A3D62)
#define COL_TEXT     lv_color_hex(0xE8F4FF)
#define COL_TEXT2    lv_color_hex(0x7F9BB3)
#define COL_OK       lv_color_hex(0x19E3B1)
#define COL_WARN     lv_color_hex(0xFFB020)
#define COL_DANGER   lv_color_hex(0xFF4D6D)

#define R_CARD 12
#define R_BTN  12
#define R_CHIP 8
#define SP_1 4
#define SP_2 8
#define SP_3 12
#define SP_4 16
#define BTN_H 40

#define FONT_SM    (&lv_font_montserrat_12)
#define FONT_MD    (&lv_font_montserrat_14)
#define FONT_LG    (&lv_font_montserrat_18)
#define FONT_XL    (&lv_font_montserrat_24)
#define FONT_CLOCK (&lv_font_montserrat_48)
#define FONT_TH    (&NotoSansThai_18)   // Thai + Latin (ข้อความผู้ใช้ทั้งหมดใช้ตัวนี้)

inline void themeScreen(lv_obj_t* scr) {
  lv_obj_remove_style_all(scr);
  lv_obj_set_style_bg_color(scr, COL_BG, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

inline void themeCard(lv_obj_t* o) {
  lv_obj_remove_style_all(o);
  lv_obj_set_style_bg_color(o, COL_SURFACE, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, R_CARD, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, COL_BORDER, 0);
  lv_obj_set_style_pad_all(o, SP_3 - 2, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

inline void themeLabel(lv_obj_t* l, lv_color_t c, const lv_font_t* f) {
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_set_style_text_font(l, f, 0);
}

// ปุ่มหลัก: ไล่สี cyan -> blue, เรืองแสงบางๆ, กดแล้วเปลี่ยนสี (ถูกกว่า transform)
inline lv_obj_t* themeButtonPrimary(lv_obj_t* parent, const char* text, int w, int h) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, R_BTN, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, COL_CYAN, 0);
  lv_obj_set_style_bg_grad_color(b, COL_BLUE, 0);
  lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_HOR, 0);
  lv_obj_set_style_shadow_width(b, 12, 0);
  lv_obj_set_style_shadow_color(b, COL_CYAN, 0);
  lv_obj_set_style_shadow_opa(b, LV_OPA_30, 0);
  lv_obj_set_style_bg_color(b, COL_BLUE, LV_STATE_PRESSED);
  lv_obj_set_style_bg_grad_color(b, COL_DEEP, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 4, LV_STATE_PRESSED);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, text);
  themeLabel(l, COL_BG, FONT_LG);
  lv_obj_center(l);
  return b;
}