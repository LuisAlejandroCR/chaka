// screen_task.h: the only owner of the screen. It runs on core 0, so drawing never stops loop() (CAN, UDP, serial).
// loop() leaves a copy of the model here and goes on. The box plays the rendered clips of its "clips" partition; when
// they do not open, or a frame cannot be read, it shows the word of the state and its cause on black. While the speaker
// sounds the picture stands still, or the amplifier would play the traffic of the display bus on top.
#pragma once

#include <stdint.h>

#include "chaka_wire.h"
#include "takeover_frames.h"

// What the screen shows. The gateway never decides: this is the decision QNX sent, with what the car says about itself (see
// AlarmRule::shows), and whether it is still fresh.
struct ScreenModel {
  bool car_alive = false;       // its frames arrive on the bus
  uint8_t car_flags = chaka::kLaserValid | chaka::kUltrasonicValid;  // of its last CarStatus: which sensors answer
  chaka::BusState bus = chaka::BusState::Stopped;
  bool wifi_up = false;
  bool qnx_alive = false;
  bool qnx_ever = false;        // heard since power-on: a link that is down was lost, not awaited
  bool decided_ever = false;    // QNX gave a decision since power-on: until then the person is at the wheel, waiting for it
  bool decision_fresh = false;
  chaka::TakeoverDecision who_drives;
  bool alarm = false;           // it sounds: the start animation does not go on under it
};

namespace screen_task {

// What happened since the last take_stats(). Times are sums over the drawn frames, except the worst one.
struct Stats {
  bool clips = false;       // the clips are on screen, not the words alone
  uint16_t frames = 0;      // a still picture is not sent again, so a clip that waits gives 0
  uint16_t skipped = 0;     // frame periods lost because the board was late
  uint16_t failed = 0;      // frames the decoder refused
  uint32_t decode_us = 0;   // decoding and painting
  uint32_t send_us = 0;     // waiting for the display bus, on top of decode_us
  uint32_t worst_us = 0;    // the slowest frame, both parts together
  uint32_t gap_us = 0;      // the longest time from one drawn frame to the next: what the eye sees as a stop
};

bool begin();
void show(const ScreenModel& m);

// Panel tuning over serial; each one prints what it set.
void set_rotation(int r);
void set_invert(bool on);
void set_swap_rb(bool on);
void set_spi_mhz(int mhz);
void set_drive(int level);  // strength of the display bus pins, 0 (weak) to 3
void set_hold(bool on);     // whether the picture stands still while the speaker sounds
void replay_intro();

bool sending();  // a frame is on its way to the panel

// The frame of the start animation on the screen, from 0, also before the first one. -1: it is over, or there are no clips.
int intro_frame();

Stats take_stats();

}  // namespace screen_task
