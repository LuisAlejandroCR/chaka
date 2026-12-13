// strip.cpp: clipping, color packing and blending of the car screen strips. See strip.h.
#include "strip.h"

namespace chaka {
namespace {

inline uint16_t swap16(uint16_t v) { return static_cast<uint16_t>((v << 8) | (v >> 8)); }
inline uint16_t pack(uint32_t r, uint32_t g, uint32_t b) {
  return swap16(static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}

struct Rgb { uint32_t r, g, b; };

// The greener a pixel, the more it moves, so the edge between the road and the floor stays smooth.
inline Rgb to_amber(Rgb c) {
  const uint32_t top = c.r > c.b ? c.r : c.b;
  if (c.g <= top) return c;
  const uint32_t over = c.g - top, red = c.r + 2 * over;
  return {red < c.g ? red : c.g, c.g - over * 3 / 8, c.b > over / 2 ? c.b - over / 2 : 0};
}

// The part of [at, at + len) inside [0, limit): skip = how much is cut at the start. False: nothing is left.
bool clip(int at, int len, int limit, int& skip, int& n) {
  skip = at < 0 ? -at : 0;
  const int end = at + len > limit ? limit - at : len;
  n = end - skip;
  return n > 0;
}

}  // namespace

uint16_t panel_color(uint8_t r, uint8_t g, uint8_t b, bool swap_rb) { return swap_rb ? pack(b, g, r) : pack(r, g, b); }

void strip_fill(Strip& s, uint16_t color) {
  for (int i = 0; i < s.w * s.h; ++i) s.px[i] = color;
}

void strip_block(Strip& s, const uint8_t* rgb, int x, int y, int w, int h, uint8_t light, bool swap_rb, bool amber) {
  int sx, sy, cols, rows;
  if (!clip(x, w, s.w, sx, cols) || !clip(y - s.top, h, s.h, sy, rows)) return;
  const int ri = swap_rb ? 2 : 0, bi = 2 - ri;
  const uint32_t k = light + 1u;
  for (int j = sy; j < sy + rows; ++j) {
    const uint8_t* in = rgb + (j * w + sx) * 3;
    uint16_t* out = s.px + (y - s.top + j) * s.w + x + sx;
    uint16_t* const end = out + cols;
    if (amber) {
      for (; out < end; ++out, in += 3) {
        const Rgb c = to_amber({in[0], in[1], in[2]});
        *out = panel_color(static_cast<uint8_t>(c.r * k >> 8), static_cast<uint8_t>(c.g * k >> 8), static_cast<uint8_t>(c.b * k >> 8), swap_rb);
      }
    } else if (light == 255) {
      for (; out < end; ++out, in += 3) *out = pack(in[ri], in[1], in[bi]);
    } else {
      for (; out < end; ++out, in += 3) *out = pack(in[ri] * k >> 8, in[1] * k >> 8, in[bi] * k >> 8);
    }
  }
}

void strip_mask(Strip& s, const uint8_t* bits, int x, int y, int w, int h, uint32_t rgb, uint8_t opacity, bool swap_rb) {
  int sx, sy, cols, rows;
  if (!clip(x, w, s.w, sx, cols) || !clip(y - s.top, h, s.h, sy, rows)) return;
  const int g = (rgb >> 8) & 0xFF;
  int r = (rgb >> 16) & 0xFF, b = rgb & 0xFF;
  if (swap_rb) {
    const int t = r;
    r = b;
    b = t;
  }
  for (int j = sy; j < sy + rows; ++j) {
    uint16_t* out = s.px + (y - s.top + j) * s.w + x + sx;
    for (int i = sx; i < sx + cols; ++i, ++out) {
      const int n = j * w + i;
      const int a = ((bits[n >> 1] >> ((n & 1) * 4)) & 15) * 17 * opacity / 255;
      if (a == 0) continue;
      const uint16_t v = swap16(*out);
      const int r0 = (v >> 8) & 0xF8, g0 = (v >> 3) & 0xFC, b0 = (v << 3) & 0xF8;
      *out = pack(static_cast<uint32_t>(r0 + (r - r0) * a / 255), static_cast<uint32_t>(g0 + (g - g0) * a / 255),
                  static_cast<uint32_t>(b0 + (b - b0) * a / 255));
    }
  }
}

uint32_t FramePacer::due(uint64_t now_us) {
  if (now_us < start_us_) return 0;
  const uint64_t started = (now_us - start_us_) * fps_ / 1000000 + 1;
  if (started <= count_) return 0;
  const uint64_t n = started - count_;
  if (n > fps_) {
    start_us_ = now_us;
    count_ = 1;
    return 1;
  }
  count_ = started;
  return static_cast<uint32_t>(n);
}

uint32_t FramePacer::wait_us(uint64_t now_us) const {
  const uint64_t next = start_us_ + (count_ * 1000000 + fps_ - 1) / fps_;
  return next > now_us ? static_cast<uint32_t>(next - now_us) : 0;
}

}  // namespace chaka
