// pins.h: the single place for every GPIO number and panel constant of both chaka nodes.
// Display pins: the box wiring confirmed on 2026-11-12. CAN pins: chosen free on both boards.
// Wiring summary in the README; change both together.
#pragma once

namespace pins {

// --- CAN (TWAI), both boards. GPIO 18 and 8 sit next to each other on the left header of the DevKitC-1
// and are not used by the box (mic 4/5/6, button 7, TFT 9-13 and 21, amp 15/16/17).
constexpr int CAN_TX = 18;
constexpr int CAN_RX = 8;  // ignored in open-drain mode: the bus is the single wire on CAN_TX
constexpr unsigned long CAN_BITRATE = 125000;  // bench: slow edges with pull-ups, short wires

// --- Gateway speaker: MAX98357A on I2S1. A tone per state change and the spoken state. Its pins must never float
// between sounds: left floating, the amp picks up the display SPI traffic as clicks and hiss.
constexpr int AMP_BCLK = 15;
constexpr int AMP_LRC = 16;
constexpr int AMP_DIN = 17;

// --- Gateway box button (to GND, internal pull-up): press = say the current state aloud.
constexpr int BOX_BUTTON = 7;

// --- Test bench of the takeover demo (bare board): the simulated car. Sensors are powered from 3V3. The knobs are
// only for tests; GPIO 8, the usual I2C pin, belongs to the CAN bus. Its other button and LED are the ones below.
constexpr int BENCH_KNOB_LASER = 1;       // 10k potentiometers between 3V3 and GND, wiper to the pin
constexpr int BENCH_KNOB_ULTRASONIC = 2;
constexpr int BENCH_KNOB_CONFIDENCE = 4;
constexpr int BENCH_DRIVER_BUTTON = 7;    // to GND: the driver takes the control, or gives it back
constexpr int BENCH_LASER_SDA = 9;        // VL53L0X
constexpr int BENCH_LASER_SCL = 10;
constexpr int BENCH_ULTRASONIC_TRIG = 11;  // US-100 with its back jumper removed (trigger/echo mode)
constexpr int BENCH_ULTRASONIC_ECHO = 12;  // 3.3 V only: an HC-SR04 at 5 V would need a divider here
// L298N motor driver of the car: the two left motors in parallel on IN1/IN2, the two right ones on IN3/IN4, speed
// as PWM on ENA/ENB (its two jumpers removed). None of the six is a strapping, flash or PSRAM pin on the N16R8, and
// none has a pull-up at reset (ESP32-S3 datasheet v2.2, table 2-1): they float until setup() drives them low, so ENA
// and ENB carry a resistor to GND. 40 and 41 are JTAG pins: free while no external debugger is used.
constexpr int BENCH_MOTOR_IN1 = 13;
constexpr int BENCH_MOTOR_IN2 = 14;
constexpr int BENCH_MOTOR_IN3 = 21;
constexpr int BENCH_MOTOR_IN4 = 47;
constexpr int BENCH_MOTOR_ENA = 40;
constexpr int BENCH_MOTOR_ENB = 41;
constexpr int BENCH_MUTE_BUTTON = 0;      // BOOT button: the whole car goes silent, or talks again
constexpr int BENCH_RGB_LED = 48;

// --- BMS simulator (bare board).
constexpr int BMS_BUTTON = 0;        // BOOT button: press to silence / wake the BMS
constexpr int BMS_RGB_LED = 48;      // board RGB LED (YD-ESP32-S3: bridge the "RGB" solder pad to connect it)
constexpr int BMS_FAULT_BUTTON = 7;  // push button to GND: each press toggles an over-temp fault (QNX must block)

// --- Gateway (the box): ILI9341 2.8" panel driven in ILI9342 mode over SPI. Backlight tied to 3V3.
constexpr int TFT_SCLK = 12;
constexpr int TFT_MOSI = 11;
constexpr int TFT_MISO = 13;
constexpr int TFT_CS = 10;
constexpr int TFT_DC = 9;
constexpr int TFT_RST = 21;
constexpr unsigned long TFT_SPI_HZ = 40000000UL;  // a full frame takes 31 ms; "spi 20" over serial goes back
constexpr int TFT_WIDTH = 320;
constexpr int TFT_HEIGHT = 240;

// Panel orientation and color of this unit. They can be tried at runtime over serial (rot / inv / bgr)
// without reflashing; write the chosen values here.
constexpr int CLIP_ROTATION = 0;     // the rendered clips are landscape: upright with the box lying flat (2026-12-12)
constexpr bool DISPLAY_INVERT = true;
constexpr bool DISPLAY_SWAP_RB = false;  // true: red and blue are swapped by the panel (MADCTL BGR)

// XPT2046 touch of the same panel: shares SCLK / MOSI / MISO with the screen, its own CS and pen IRQ.
constexpr int TOUCH_CS = 41;
constexpr int TOUCH_IRQ = 42;
constexpr uint32_t TOUCH_SPI_HZ = 1000000UL;
// Resistive panel: a stylus or a firm nail works, a light finger does not. Values from calibrateTouch()
// in the touch_test env with CLIP_ROTATION 0 (2026-12-17); run it again if the panel is remounted.
constexpr uint16_t TOUCH_CAL[8] = {549, 359, 3762, 286, 438, 3760, 3660, 3650};

}  // namespace pins
