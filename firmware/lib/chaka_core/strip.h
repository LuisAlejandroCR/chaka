// strip.h: pixel work of one strip (a few full-width lines) of the car screen, and the pace of its frames.
// Pure logic (no Arduino). Pixels are RGB565 with the high byte first, the order the panel takes over DMA.
#pragma once

#include <stdint.h>

namespace chaka {

struct Strip {
  uint16_t* px;
  int w, h;
  int top;  // line of the frame where the strip starts
};

// One color in panel order.
uint16_t panel_color(uint8_t r, uint8_t g, uint8_t b, bool swap_rb);

void strip_fill(Strip& s, uint16_t color);
// A block of RGB888 pixels at (x, y) of the frame. light 255 leaves it as it is, 0 turns it black. What falls outside the strip is left out.
// amber: what is green comes out amber and the rest keeps its color, so the road of AUTO becomes the one of a warning.
void strip_block(Strip& s, const uint8_t* rgb, int x, int y, int w, int h, uint8_t light, bool swap_rb, bool amber = false);
// What strip_ycc needs to know of the light and the panel: each part of a pixel already dimmed, cut to 0..255 and in its bits.
struct Tones {
  static constexpr int kBelow = 512, kAbove = 768;  // how far outside 0..255 a part can fall before it is cut
  uint16_t r[kBelow + kAbove], g[kBelow + kAbove], b[kBelow + kAbove];
  uint8_t light;
  bool swap_rb, ready;
};
void tones_set(Tones& t, uint8_t light, bool swap_rb);  // costs nothing when neither changed
// A block of 16x16 pixels as the JPEG decoder leaves it, before any RGB: four 8x8 blocks of Y, one of Cb and one of Cr, which
// are shared by 2x2 pixels. (x, y) is inside the strip with the whole block. Same pixels as strip_block on the RGB of the
// decoder, dither included, in less than half the time: the amber is worked out once for each 2x2.
void strip_ycc(Strip& s, const Tones& t, const int16_t* ycc, int x, int y, bool amber);
// A 4-bit opacity mask (two pixels per byte, low half first, rows packed without padding) in one color.
void strip_mask(Strip& s, const uint8_t* bits, int x, int y, int w, int h, uint32_t rgb, uint8_t opacity, bool swap_rb);

// Says how many frame periods started since the last call: 0 = wait, 1 = on time, more = the late frames are skipped,
// so a clip lasts the same on a slow board. After a stall of over a second it goes on from there, skipping nothing.
class FramePacer {
 public:
  explicit FramePacer(uint8_t fps) : fps_(fps ? fps : 1) {}
  void restart(uint64_t now_us) { start_us_ = now_us, count_ = 0; }
  uint32_t due(uint64_t now_us);
  uint32_t wait_us(uint64_t now_us) const;  // until the next period starts

 private:
  uint8_t fps_;
  uint64_t start_us_ = 0;
  uint64_t count_ = 0;  // periods already given
};

}  // namespace chaka
