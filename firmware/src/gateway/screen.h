// screen.h: what the box screen shows, and the drawing of it. The gateway never decides: it shows the decision
// QNX sent, and "NO DECISION" whenever that decision or the QNX link is stale (fail closed on screen too).
#pragma once

#include <stdint.h>

#include "demo_frames.h"

struct ScreenModel {
  // BMS, from the bus.
  bool bms_alive = false;
  uint32_t bms_age_ms = 0;
  bool bms_ever = false;
  chaka::BmsStatus bms;
  uint8_t bms_faults = 0;
  // QNX, from UDP.
  bool qnx_alive = false;
  bool decision_fresh = false;
  chaka::GuardDecision decision;
  // Link and bus.
  bool wifi_up = false;
  char ip[16] = "";
  uint16_t udp_port = 0;
  chaka::BusState bus = chaka::BusState::Stopped;
  uint8_t tec = 0;
  uint8_t rec = 0;
  uint32_t rx_frames = 0;
  const char* can_mode = "";
};

class Screen {
 public:
  bool begin();
  void boot_animation();  // CAN ... QNX, about 2 s, once at power-on
  void draw(const ScreenModel& m);
  // Runtime tuning over serial, so the panel can be set without reflashing.
  void set_rotation(int r);
  void set_invert(bool on);
  void set_swap_rb(bool on);
  void reset_links() { can_ever_ = wifi_ever_ = qnx_ever_ = false; }  // for the demo states

 private:
  uint16_t color(uint32_t rgb) const;  // #RRGGBB -> RGB565, honoring the red/blue swap
  enum class Link { Never, Up, Lost };  // grey, white, red/amber with a cross
  void chip(int kind, Link state);       // kind: 0 CAN, 1 Wi-Fi, 2 QNX
  // A link that was up once and is down now reads "lost", not "never".
  bool can_ever_ = false, wifi_ever_ = false, qnx_ever_ = false;
  bool swap_rb_ = false;
  bool ok_ = false;
};
