// strip.cpp: clipping, color conversion and blending of the car screen strips. See strip.h.
// strip_ycc and strip_mask run on every pixel of every frame: 10 cycles more in strip_ycc are 3 ms more per frame.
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

inline int within(int v, int low, int high) { return v < low ? low : v > high ? high : v; }
inline int cut(int v) { return within(v, 0, 255); }

// From one part of a color to another. m = opacity * 0x8081, which makes >> 23 the same as / 255.
inline uint32_t mix(int from, int to, uint32_t m) {
  return static_cast<uint32_t>(to >= from ? from + static_cast<int>(static_cast<uint32_t>(to - from) * m >> 23)
                                          : from - static_cast<int>(static_cast<uint32_t>(from - to) * m >> 23));
}

// The dither of the decoder in LovyanGFX, added to Y.
constexpr int8_t kDither[16] = {0, 4, 1, 5, -2, 2, -1, 3, 1, 5, 0, 4, -1, 3, -2, 2};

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

void tones_set(Tones& t, uint8_t light, bool swap_rb) {
  if (t.ready && t.light == light && t.swap_rb == swap_rb) return;
  const uint32_t k = light + 1u;
  for (int i = 0; i < Tones::kBelow + Tones::kAbove; ++i) {
    const uint8_t v = static_cast<uint8_t>(static_cast<uint32_t>(cut(i - Tones::kBelow)) * k >> 8);
    t.r[i] = panel_color(v, 0, 0, swap_rb);
    t.g[i] = panel_color(0, v, 0, swap_rb);
    t.b[i] = panel_color(0, 0, v, swap_rb);
  }
  t.light = light, t.swap_rb = swap_rb, t.ready = true;
}

namespace {

struct Chroma { int r, g, b; };  // what is added to Y for each part of the pixel

inline Chroma chroma_of(int cb, int cr) {
  const int u = within(cb - 128, -160, 160), v = within(cr - 128, -160, 160);  // bad data stays inside the tables
  return {358 * v >> 8, -((88 * u + 182 * v) >> 8), 453 * u >> 8};
}

// The long way, for the few pixels where a part is cut before it turns amber. Apart, so the loop keeps its registers.
__attribute__((noinline)) uint16_t cut_pixel(const Tones& t, int l, const Chroma& c, bool amber) {
  Rgb p = {static_cast<uint32_t>(cut(l + c.r)), static_cast<uint32_t>(cut(l + c.g)), static_cast<uint32_t>(cut(l + c.b))};
  if (amber) p = to_amber(p);
  return static_cast<uint16_t>(t.r[Tones::kBelow + p.r] | t.g[Tones::kBelow + p.g] | t.b[Tones::kBelow + p.b]);
}

}  // namespace

void strip_ycc(Strip& s, const Tones& t, const int16_t* ycc, int x, int y, bool amber) {
  const int16_t* cb = ycc + 4 * 64;
  const int w = s.w;
  for (int j = 0; j < 16; j += 2) {
    const int16_t* in = ycc + (j & 8) * 16 + (j & 7) * 8;
    uint16_t* out = s.px + (y - s.top + j) * w + x;
    for (int i = 0; i < 16; i += 2, ++cb, in += 2, out += 2) {
      if (i == 8) in += 64 - 8;  // the block on the right
      const Chroma c = chroma_of(cb[0], cb[64]);
      int r = c.r, g = c.g, b = c.b;
      // How far Y can go with these three. Outside, the long way.
      int low = -200, high = 455;
      const int over = g - (r > b ? r : b);
      if (amber && over > 0) {
        low = -(r < b ? r : b);
        high = 255 - g;
        const int red = r + 2 * over;
        r = red < g ? red : g;
        g -= over * 3 / 8;
        b -= over / 2;
      }
      const int8_t* d = kDither + (j & 2) * 4 + (i & 2);
      const int l0 = in[0] + d[0], l1 = in[1] + d[1], l2 = in[8] + d[4], l3 = in[9] + d[5];
      const int down0 = l0 < l1 ? l0 : l1, down2 = l2 < l3 ? l2 : l3, up0 = l0 < l1 ? l1 : l0, up2 = l2 < l3 ? l3 : l2;
      if ((down0 < down2 ? down0 : down2) >= low && (up0 > up2 ? up0 : up2) <= high) {
        const uint16_t *tr = t.r + Tones::kBelow + r, *tg = t.g + Tones::kBelow + g, *tb = t.b + Tones::kBelow + b;
        out[0] = static_cast<uint16_t>(tr[l0] | tg[l0] | tb[l0]);
        out[1] = static_cast<uint16_t>(tr[l1] | tg[l1] | tb[l1]);
        out[w] = static_cast<uint16_t>(tr[l2] | tg[l2] | tb[l2]);
        out[w + 1] = static_cast<uint16_t>(tr[l3] | tg[l3] | tb[l3]);
      } else {
        out[0] = cut_pixel(t, l0, c, amber);
        out[1] = cut_pixel(t, l1, c, amber);
        out[w] = cut_pixel(t, l2, c, amber);
        out[w + 1] = cut_pixel(t, l3, c, amber);
      }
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
  uint32_t m[16];  // of each step of the mask. 0: nothing to paint
  for (uint32_t i = 0; i < 16; ++i) m[i] = i * 17 * opacity / 255 * 0x8081;
  const uint32_t whole = 255u * 0x8081;
  const uint16_t full = pack(static_cast<uint32_t>(r), static_cast<uint32_t>(g), static_cast<uint32_t>(b));
  // Most of a big mask is its last step: the dark disc of the countdown. Its blend is worked out once for each part of a pixel.
  uint16_t tr[32], tg[64], tb[32];
  const uint32_t last = cols * rows > 400 && m[15] != whole ? m[15] : 0;
  for (int i = 0; last && i < 64; ++i) {
    tg[i] = pack(0, mix(i << 2, g, last), 0);
    if (i < 32) tr[i] = pack(mix(i << 3, r, last), 0, 0), tb[i] = pack(0, 0, mix(i << 3, b, last));
  }
  // The parts of *out are where the swapped bytes leave them: red at bit 3, blue at bit 8, green split between both ends.
  const auto by_last = [&](uint32_t v) { return static_cast<uint16_t>(tr[(v >> 3) & 31] | tg[(v & 7) << 3 | v >> 13] | tb[(v >> 8) & 31]); };
  for (int j = sy; j < sy + rows; ++j) {
    uint16_t* out = s.px + (y - s.top + j) * s.w + x + sx;
    for (int n = j * w + sx, end = n + cols; n < end; ++n, ++out) {
      if (last && !(n & 1)) {
        for (; n + 1 < end && bits[n >> 1] == 0xFF; n += 2, out += 2) out[0] = by_last(out[0]), out[1] = by_last(out[1]);
        if (n >= end) break;
      }
      const uint8_t two = bits[n >> 1];
      if (two == 0 && !(n & 1)) {  // a mask is mostly empty: both pixels at once
        ++n, ++out;
        continue;
      }
      const uint32_t a = m[(two >> ((n & 1) * 4)) & 15];
      if (a == 0) continue;
      if (a == whole) {
        *out = full;
        continue;
      }
      const uint16_t v = swap16(*out);
      *out = pack(mix((v >> 8) & 0xF8, r, a), mix((v >> 3) & 0xFC, g, a), mix((v << 3) & 0xF8, b, a));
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
