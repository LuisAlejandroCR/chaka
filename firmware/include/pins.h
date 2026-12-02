// pins.h: the single place for every GPIO number and panel constant of both chaka nodes.
// Display pins: the box wiring confirmed in an earlier project (2026-11-12). CAN pins: chosen free on both boards.
// Wiring summary in the README; change both together.
#pragma once

namespace pins {

// --- CAN (TWAI), both boards. GPIO 18 and 8 sit next to each other on the left header of the DevKitC-1
// and are not used by the box (mic 4/5/6, button 7, TFT 9-13 and 21, amp 15/16/17).
constexpr int CAN_TX = 18;
constexpr int CAN_RX = 8;  // ignored in open-drain mode: the bus is the single wire on CAN_TX
constexpr unsigned long CAN_BITRATE = 125000;  // bench: slow edges with pull-ups, short wires

// --- Gateway speaker: MAX98357A on I2S1. Not played yet, but its pins must never float: left floating, the amp
// picks up the display SPI traffic as clicks and hiss (fixed the same way in lend4iu-box, 2026-11).
constexpr int AMP_BCLK = 15;
constexpr int AMP_LRC = 16;
constexpr int AMP_DIN = 17;

// --- BMS simulator (bare board).
constexpr int BMS_BUTTON = 0;  // BOOT button: press to silence / wake the BMS

// --- Gateway (the box): ILI9341 2.8" panel driven in ILI9342 mode over SPI. Backlight tied to 3V3.
constexpr int TFT_SCLK = 12;
constexpr int TFT_MOSI = 11;
constexpr int TFT_MISO = 13;
constexpr int TFT_CS = 10;
constexpr int TFT_DC = 9;
constexpr int TFT_RST = 21;
constexpr unsigned long TFT_SPI_HZ = 20000000UL;
constexpr int TFT_WIDTH = 320;
constexpr int TFT_HEIGHT = 240;

// Panel orientation and color, as in an earlier project. They can be tried at runtime over serial (rot / inv / bgr)
// without reflashing; write the chosen values here.
constexpr int DISPLAY_ROTATION = 1;  // portrait: the panel stands upright in the box (2026-12-02)
constexpr bool DISPLAY_INVERT = true;
constexpr bool DISPLAY_SWAP_RB = false;  // true: red and blue are swapped by the panel (MADCTL BGR)

}  // namespace pins
