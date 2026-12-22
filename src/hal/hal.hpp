#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include "app_config.h"

class LumoGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel_instance;
  lgfx::Bus_SPI       _bus_instance;
  lgfx::Touch_FT5x06  _touch_instance;

public:
  LumoGFX() {
    auto cfg = _bus_instance.config();
    cfg.spi_host = SPI2_HOST;
    cfg.spi_mode = 0;
    cfg.freq_write = 40000000;
    cfg.freq_read  = 16000000;
    cfg.spi_3wire  = false;
    cfg.use_lock   = true;
    cfg.dma_channel = SPI_DMA_CH_AUTO;
    cfg.pin_sclk = PIN_LCD_SCK;
    cfg.pin_mosi = PIN_LCD_MOSI;
    cfg.pin_miso = PIN_LCD_MISO;
    cfg.pin_dc   = PIN_LCD_DC;
    _bus_instance.config(cfg);
    _panel_instance.setBus(&_bus_instance);

    auto pcfg = _panel_instance.config();
    pcfg.pin_cs   = PIN_LCD_CS;
    pcfg.pin_rst  = PIN_LCD_RST;
    pcfg.pin_busy = -1;
    pcfg.memory_width  = LCD_NATIVE_W;
    pcfg.memory_height = LCD_NATIVE_H;
    pcfg.panel_width   = LCD_NATIVE_W;
    pcfg.panel_height  = LCD_NATIVE_H;
    pcfg.offset_x = 0;
    pcfg.offset_y = 0;
    pcfg.offset_rotation = 0;
    pcfg.dummy_read_pixel = 8;
    pcfg.dummy_read_bits  = 1;
    pcfg.readable = true;
    pcfg.invert   = true;  // สำคัญมากสำหรับจอ IPS
    pcfg.rgb_order = false;
    pcfg.dlen_16bit = false;
    pcfg.bus_shared = false;
    _panel_instance.config(pcfg);

    auto tcfg = _touch_instance.config();
    tcfg.x_min = 0;
    tcfg.x_max = 240;
    tcfg.y_min = 0;
    tcfg.y_max = 320;
    tcfg.pin_int = PIN_TP_INT;
    tcfg.pin_rst = PIN_TP_RST;
    tcfg.bus_shared = false;
    tcfg.offset_rotation = TOUCH_OFFSET_ROTATION;  // แก้ touch กลับด้าน 180°
    tcfg.i2c_port = I2C_NUM_0;
    tcfg.i2c_addr = I2C_ADDR_TOUCH;
    tcfg.pin_sda  = PIN_I2C_SDA;
    tcfg.pin_scl  = PIN_I2C_SCL;
    tcfg.freq = I2C_FREQ_HZ;
    _touch_instance.config(tcfg);
    _panel_instance.setTouch(&_touch_instance);

    setPanel(&_panel_instance);
  }
};

extern LumoGFX lcd;

inline void initHAL() {
  lcd.init();
  lcd.setRotation(LCD_ROTATION);

  pinMode(PIN_LCD_BL, OUTPUT);
  ledcAttach(PIN_LCD_BL, BL_PWM_FREQ, BL_PWM_BITS);
  ledcWrite(PIN_LCD_BL, (1 << BL_PWM_BITS) - 1);
}