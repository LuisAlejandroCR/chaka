// lgfx_panel.h: LovyanGFX device for the 320x240 ILI9342-mode panel of the box.
#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <driver/gpio.h>

#include "pins.h"

class PanelLGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9342 panel_;
  lgfx::Bus_SPI bus_;

 public:
  PanelLGFX() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = pins::TFT_SPI_HZ;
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
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.invert = pins::DISPLAY_INVERT;
      cfg.rgb_order = false;
      cfg.readable = false;
      cfg.bus_shared = false;
      panel_.config(cfg);
    }
    setPanel(&panel_);
  }
  void set_spi_hz(uint32_t hz) { bus_.setClock(hz); }  // from the next transfer on
  void set_drive(int level) {
    for (int pin : {pins::TFT_SCLK, pins::TFT_MOSI, pins::TFT_CS, pins::TFT_DC}) {
      gpio_set_drive_capability(static_cast<gpio_num_t>(pin), static_cast<gpio_drive_cap_t>(level));
    }
  }
};
