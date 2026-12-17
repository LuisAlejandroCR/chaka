// main.cpp (touch_test): checks the XPT2046 touch of the box panel before it goes into the gateway.
// Draws a dot where the screen is touched and prints the raw reading over serial ("raw x y z  ->  px py").
// Upload with the gateway partition table, so the screen clips stay; upload gateway again afterwards.
#include <Arduino.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "pins.h"

class TouchLGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9342 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Touch_XPT2046 touch_;

 public:
  TouchLGFX() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 20000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = pins::TFT_SCLK;
      cfg.pin_mosi = pins::TFT_MOSI;
      cfg.pin_miso = pins::TFT_MISO;
      cfg.pin_dc = pins::TFT_DC;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = pins::TFT_CS;
      cfg.pin_rst = pins::TFT_RST;
      cfg.pin_busy = -1;
      cfg.panel_width = pins::TFT_WIDTH;
      cfg.panel_height = pins::TFT_HEIGHT;
      cfg.memory_width = pins::TFT_WIDTH;
      cfg.memory_height = pins::TFT_HEIGHT;
      cfg.invert = pins::DISPLAY_INVERT;
      cfg.rgb_order = false;
      cfg.readable = false;
      cfg.bus_shared = true;  // the touch chip sits on the same wires
      panel_.config(cfg);
    }
    {
      auto cfg = touch_.config();
      cfg.x_min = 0;
      cfg.x_max = 4095;
      cfg.y_min = 0;
      cfg.y_max = 4095;
      cfg.pin_int = pins::TOUCH_IRQ;
      cfg.bus_shared = true;
      cfg.offset_rotation = 0;
      cfg.spi_host = SPI2_HOST;
      cfg.freq = pins::TOUCH_SPI_HZ;
      cfg.pin_sclk = pins::TFT_SCLK;
      cfg.pin_mosi = pins::TFT_MOSI;
      cfg.pin_miso = pins::TFT_MISO;
      cfg.pin_cs = pins::TOUCH_CS;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
    setPanel(&panel_);
  }
};

static TouchLGFX lcd;

void setup() {
  Serial.begin(115200);
  lcd.init();
  lcd.setRotation(pins::CLIP_ROTATION);
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  lcd.setTextSize(2);
  lcd.drawString("tap the tip of each arrow", 20, 110);
  Serial.println("touch_test: calibration, tap the tip of each arrow");
  // LovyanGFX draws an arrow in each corner; the 8 numbers map raw readings to pixels.
  uint16_t cal[8];
  lcd.calibrateTouch(cal, TFT_WHITE, TFT_BLACK, 24);
  Serial.printf("CAL %u %u %u %u %u %u %u %u\n", cal[0], cal[1], cal[2], cal[3], cal[4], cal[5], cal[6],
                cal[7]);
  lcd.fillScreen(TFT_BLACK);
  lcd.drawString("calibrated: draw!", 60, 110);
}

void loop() {
  static uint32_t last_idle = 0;
  lgfx::touch_point_t raw;
  int32_t px, py;
  if (lcd.getTouch(&px, &py)) {
    lcd.getTouchRaw(&raw, 1);
    Serial.printf("raw %4d %4d z %4d  ->  %3d %3d  irq %d\n", raw.x, raw.y, raw.size, (int)px, (int)py,
                  digitalRead(pins::TOUCH_IRQ));
    lcd.fillCircle(px, py, 4, TFT_GREEN);
    delay(40);
  } else if (millis() - last_idle > 2000) {
    last_idle = millis();
    Serial.printf("idle  irq %d\n", digitalRead(pins::TOUCH_IRQ));
  }
}
