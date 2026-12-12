// screen_task.h: the only owner of the screen. It runs on core 0, so drawing never stops loop() (CAN, UDP, serial).
// loop() leaves a copy of the model here and goes on. With a valid "clips" partition the car demo plays the rendered
// clips; without it, and in the battery demo, the box shows the drawn screen of screen.h. While the speaker sounds the
// clips stand still, or the amplifier would play the traffic of the display bus on top.
#pragma once

#include <stdint.h>

#include "screen.h"

namespace screen_task {

// What happened since the last take_stats(). Times are sums over the drawn frames, except the worst one.
struct Stats {
  bool clips = false;       // the clips are on screen, not the drawn one
  uint16_t frames = 0;      // a still picture is not sent again, so a clip that waits gives 0
  uint16_t skipped = 0;     // frame periods lost because the board was late
  uint16_t failed = 0;      // frames the decoder refused
  uint32_t decode_us = 0;   // decoding and painting
  uint32_t send_us = 0;     // waiting for the display bus, on top of decode_us
  uint32_t worst_us = 0;    // the slowest frame, both parts together
};

bool begin();
void show(const ScreenModel& m);

// Panel tuning over serial; each one prints what it set.
void set_rotation(int r);  // of what is on screen now: the clips and the drawn screen have one each
void set_invert(bool on);
void set_swap_rb(bool on);
void set_spi_mhz(int mhz);
void set_drive(int level);  // strength of the display bus pins, 0 (weak) to 3
void set_hold(bool on);     // whether the clips stand still while the speaker sounds
void replay_intro();
void set_links_seen(bool seen);  // drawn screen: whether a link that is down reads "lost" or "never"

bool sending();  // a frame of the clips is on its way to the panel

Stats take_stats();

}  // namespace screen_task
