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
  void draw(const ScreenModel& m);
  // Runtime tuning over serial, so the panel can be set without reflashing.
  void set_rotation(int r);
  void set_invert(bool on);
  void set_swap_rb(bool on);

 private:
  uint32_t color(uint32_t rgb) const;  // #RRGGBB -> panel color, honoring the red/blue swap
  bool swap_rb_ = false;
  bool ok_ = false;
};
