// screen.cpp: the box screen as designed with Gemini (2026-12-02): a boot animation (CAN -> QNX), then three
// status chips, the QNX decision as one symbol and one word, and what it is about: two distances (takeover demo) or
// the battery. Diagnostics stay on the serial port.
// Full-frame drawing into a PSRAM sprite pushed in one go (no flicker), on a 240x320 grid scaled to the sprite.
#include "screen.h"

#include <math.h>
#include <stdio.h>

#include "lgfx_panel.h"
#include "pins.h"

namespace {

LGFX_Sprite frame;

}  // namespace

bool Screen::begin() {
  swap_rb_ = pins::DISPLAY_SWAP_RB;
  rotation_ = pins::DISPLAY_ROTATION;
  lcd_.init();
  lcd_.setRotation(rotation_);
  frame.setColorDepth(16);
  frame.setPsram(true);
  ok_ = frame.createSprite(lcd_.width(), lcd_.height()) != nullptr;
  if (!ok_) {
    lcd_.fillScreen(TFT_RED);
    lcd_.setTextColor(TFT_WHITE);
    lcd_.drawString("DISPLAY ERROR: no PSRAM sprite", 4, 4);
  }
  return ok_;
}

void Screen::set_rotation(int r) {
  rotation_ = r & 7;
  lcd_.setRotation(rotation_);
  if (ok_) {
    frame.deleteSprite();
    ok_ = frame.createSprite(lcd_.width(), lcd_.height()) != nullptr;
  }
}

void Screen::resume() { lcd_.setRotation(rotation_); }
void Screen::set_swap_rb(bool on) { swap_rb_ = on; }

// #RRGGBB -> RGB565. It must stay a 16-bit type: LovyanGFX reads a 32-bit value as RGB888.
uint16_t Screen::color(uint32_t rgb) const {
  uint8_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
  if (swap_rb_) {
    const uint8_t t = r;
    r = b;
    b = t;
  }
  return lgfx::color565(r, g, b);
}

// Boot animation "CAN -> QNX", screen A of the Gemini design (2026-12-02): 26 full frames at 10 fps.
// Coordinates are the design's 240x320 grid, scaled to the sprite so a rotation change does not break it.
void Screen::boot_animation() {
  if (!ok_) return;
  const float sx = frame.width() / 240.0f, sy = frame.height() / 320.0f;
  auto X = [sx](int v) { return (int)(v * sx); };
  auto Y = [sy](int v) { return (int)(v * sy); };
  const uint16_t bg = color(0x0F1115), text = color(0xF4F6F8), blue = color(0x38BDF8), can_fill = color(0x182635);
  const uint16_t off_fill = color(0x181C24), off_edge = color(0x475166), off_text = color(0x94A0B4);
  const uint16_t amber = color(0xF5B800);

  for (int f = 0; f < 26; ++f) {
    const int phase = f < 8 ? 1 : f < 16 ? 2 : f < 22 ? 3 : 4;
    const bool flash_on = (f % 2) == 0;  // phase 4 pulses in amber
    frame.fillScreen(bg);

    frame.setFont(&fonts::FreeSansBold18pt7b);
    frame.setTextDatum(textdatum_t::baseline_center);
    frame.setTextColor(text);
    frame.drawString("chaka", X(120), Y(72));
    frame.drawWideLine(X(84), Y(88), X(156), Y(88), 1.5f, blue);

    // CAN node, always lit.
    frame.fillRoundRect(X(18), Y(132), X(74), Y(56), 12, can_fill);
    for (int t = 0; t < 3; ++t) frame.drawRoundRect(X(18) + t, Y(132) + t, X(74) - 2 * t, Y(56) - 2 * t, 12 - t, blue);
    frame.setFont(&fonts::FreeSansBold12pt7b);
    frame.drawString("CAN", X(55), Y(166));

    // The bridge grows during phase 2; the arrow head lands in phase 3.
    if (phase >= 2) {
      const int x2 = phase == 2 ? 98 + (132 - 98) * (f - 8 + 1) / 8 : 132;
      frame.drawWideLine(X(98), Y(160), X(x2), Y(160), 3.0f, blue);
      if (phase == 2) frame.fillCircle(X(x2), Y(160), 5, blue);
      else frame.fillTriangle(X(128), Y(148), X(144), Y(160), X(128), Y(172), blue);
    }

    // QNX node: off, then lit blue, then pulsing amber (fail-closed start).
    uint16_t q_fill = off_fill, q_edge = off_edge, q_text = off_text;
    if (phase == 3) q_fill = q_edge = blue, q_text = bg;
    if (phase == 4) q_fill = q_edge = flash_on ? amber : off_fill, q_text = flash_on ? bg : off_text;
    frame.fillRoundRect(X(148), Y(132), X(74), Y(56), 12, q_fill);
    for (int t = 0; t < 3; ++t) frame.drawRoundRect(X(148) + t, Y(132) + t, X(74) - 2 * t, Y(56) - 2 * t, 12 - t, q_edge);
    frame.setTextColor(q_text);
    frame.drawString("QNX", X(185), Y(166));

    // Progress bar: 25, 50, 75, 100 %.
    const int bar_w[5] = {0, 36, 72, 108, 144};
    frame.fillRoundRect(X(48), Y(248), X(144), Y(8), 4, off_fill);
    frame.fillRoundRect(X(48), Y(248), X(bar_w[phase]), Y(8), 4, phase == 4 ? (flash_on ? amber : off_fill) : blue);

    frame.pushSprite(&lcd_, 0, 0);
    delay(100);
  }
}

// Main screen, screens B-E of the Gemini design (2026-12-02), on its 240x320 grid scaled to the sprite.
namespace {
float g_sx = 1, g_sy = 1;
int X(int v) { return (int)(v * g_sx); }
int Y(int v) { return (int)(v * g_sy); }
}  // namespace

// One status chip of the top bar. Grey: never seen. White: up. Lost: red (CAN, Wi-Fi) or amber (QNX) with a cross.
void Screen::chip(int kind, Link state) {
  const int x0 = 12 + kind * 74;
  uint32_t fill = 0x181C24, edge = 0x475166, ink = 0x94A0B4;
  int stroke = 2;
  if (state == Link::Up) fill = 0x222A35, edge = 0xF4F6F8, ink = 0xF4F6F8;
  if (state == Link::Lost) {
    stroke = 3;
    if (kind == 2) fill = 0x382A04, edge = 0xF5B800, ink = 0xFFF0B8;
    else fill = 0x3D1216, edge = 0xFF5C5C, ink = 0xFFD6D8;
  }
  frame.fillRoundRect(X(x0), Y(12), X(68), Y(36), 8, color(fill));
  for (int t = 0; t < stroke; ++t) frame.drawRoundRect(X(x0) + t, Y(12) + t, X(68) - 2 * t, Y(36) - 2 * t, 8 - t, color(edge));
  const int cx = x0 + 34 - (state == Link::Lost ? 2 : 0);
  if (kind == 1) {
    for (int r : {19, 13, 7}) frame.fillArc(X(cx), Y(40), r + 1, r - 2, 225, 315, color(ink));
    frame.fillCircle(X(cx), Y(40), 3, color(ink));
  } else {
    frame.setFont(&fonts::FreeSansBold9pt7b);
    frame.setTextDatum(textdatum_t::baseline_center);
    frame.setTextColor(color(ink));
    frame.drawString(kind == 0 ? "CAN" : "QNX", X(cx), Y(35));
  }
  if (state == Link::Lost) {
    const int mx = x0 + 56;
    frame.drawWideLine(X(mx), Y(17), X(mx + 6), Y(23), 1.0f, color(edge));
    frame.drawWideLine(X(mx + 6), Y(17), X(mx), Y(23), 1.0f, color(edge));
  }
}

void Screen::draw(const ScreenModel& m) {
  if (!ok_) return;
  g_sx = frame.width() / 240.0f;
  g_sy = frame.height() / 320.0f;
  frame.fillScreen(color(0x0F1115));

  // Top bar: the three links.
  const bool can_up = (m.takeover ? m.car_alive : m.bms_alive) && m.bus == chaka::BusState::Running;
  can_ever_ |= can_up;
  wifi_ever_ |= m.wifi_up;
  qnx_ever_ |= m.qnx_alive;
  auto state = [](bool up, bool ever) { return up ? Link::Up : ever ? Link::Lost : Link::Never; };
  chip(0, state(can_up, can_ever_));
  chip(1, state(m.wifi_up, wifi_ever_));
  chip(2, state(m.qnx_alive, qnx_ever_));

  if (m.takeover) draw_takeover(m);
  else draw_battery(m);
  frame.pushSprite(&lcd_, 0, 0);
}

// Question mark on amber: a 270-degree hook, a stem and a dot.
void Screen::unsure_card() {
  const uint16_t mark = color(0x0F1115);
  frame.fillRoundRect(X(12), Y(60), X(216), Y(168), 16, color(0xF5B800));
  frame.fillArc(X(120), Y(108), 25, 15, 180, 360, mark);
  frame.fillArc(X(120), Y(108), 25, 15, 0, 90, mark);
  frame.fillCircle(X(100), Y(108), 5, mark);
  frame.drawWideLine(X(120), Y(128), X(120), Y(140), 5.0f, mark);
  frame.fillCircle(X(120), Y(158), 6, mark);
  frame.setFont(&fonts::FreeSansBold18pt7b);
  frame.setTextDatum(textdatum_t::baseline_center);
  frame.setTextColor(mark);
  frame.drawString("UNSURE", X(120), Y(208));
}

// Who drives, as QNX said it and only while it is fresh: AUTO green, STOP red, DRIVER blue, with the reason below.
void Screen::draw_takeover(const ScreenModel& m) {
  if (!m.qnx_alive || !m.decision_fresh) {
    unsure_card();
  } else {
    const chaka::Takeover d = m.who_drives.decision;
    const uint16_t mark = color(0xFFFFFF);
    const uint32_t card = d == chaka::Takeover::Auto ? 0x0D7336 : d == chaka::Takeover::Stop ? 0xC81E1E : 0x1D4ED8;
    const uint16_t back = color(card);
    frame.fillRoundRect(X(12), Y(60), X(216), Y(168), 16, back);
    const int cx = X(120), cy = Y(114);
    if (d == chaka::Takeover::Auto) {
      // Two arrow heads: the car goes on by itself.
      for (int dx : {-24, 10}) frame.fillTriangle(cx + dx, cy - 32, cx + dx + 32, cy, cx + dx, cy + 32, mark);
    } else if (d == chaka::Takeover::Stop) {
      // The road sign: a filled octagon with a bar.
      int px = cx + (int)lroundf(40 * cosf((float)M_PI / 8)), py = cy + (int)lroundf(40 * sinf((float)M_PI / 8));
      for (int i = 1; i <= 8; ++i) {
        const float a = (float)M_PI / 8 + i * (float)M_PI / 4;
        const int qx = cx + (int)lroundf(40 * cosf(a)), qy = cy + (int)lroundf(40 * sinf(a));
        frame.fillTriangle(cx, cy, px, py, qx, qy, mark);
        px = qx;
        py = qy;
      }
      frame.fillRect(cx - 24, cy - 7, 48, 14, back);
    } else {
      // A steering wheel: the human drives.
      frame.fillArc(cx, cy, 40, 31, 0, 360, mark);
      frame.fillCircle(cx, cy, 10, mark);
      frame.drawWideLine(cx - 34, cy, cx + 34, cy, 4.0f, mark);
      frame.drawWideLine(cx, cy, cx, cy + 34, 4.0f, mark);
    }
    frame.setTextDatum(textdatum_t::baseline_center);
    frame.setTextColor(mark);
    frame.setFont(&fonts::FreeSansBold18pt7b);
    frame.drawString(chaka::takeover_name(d), X(120), Y(192));
    frame.setFont(&fonts::FreeSansBold9pt7b);
    frame.drawString(chaka::takeover_reason_name(m.who_drives.reason), X(120), Y(216));
  }

  // The two distances the car reports, side by side: what the decision is about.
  const struct { const char* name; uint16_t mm; bool valid; } sensor[2] = {
      {"LASER", m.car.laser_mm, (m.car.flags & chaka::kLaserValid) != 0},
      {"SOUND", m.car.ultrasonic_mm, (m.car.flags & chaka::kUltrasonicValid) != 0},
  };
  for (int i = 0; i < 2; ++i) {
    const int x0 = 12 + i * 112;
    const bool shown = m.car_alive && sensor[i].valid;
    frame.fillRoundRect(X(x0), Y(240), X(104), Y(68), 14, color(0x181C24));
    for (int t = 0; t < 2; ++t) frame.drawRoundRect(X(x0) + t, Y(240) + t, X(104) - 2 * t, Y(68) - 2 * t, 14 - t, color(0x2E3646));
    frame.setTextColor(color(0x94A0B4));
    frame.setFont(&fonts::FreeSansBold9pt7b);
    frame.drawString(sensor[i].name, X(x0 + 52), Y(262));
    char text[12] = "?";
    if (shown) snprintf(text, sizeof(text), "%u cm", (sensor[i].mm + 5) / 10);
    frame.setTextColor(color(shown ? 0xF4F6F8 : 0x94A0B4));
    frame.setFont(&fonts::FreeSansBold12pt7b);
    frame.drawString(text, X(x0 + 52), Y(294));
  }
}

void Screen::draw_battery(const ScreenModel& m) {
  // Decision card: only what QNX said, and only while it is fresh. Otherwise "unsure" (fail closed).
  int decision = 0;  // 0 unknown, 1 allow, 2 block
  if (m.qnx_alive && m.decision_fresh) {
    if (m.decision.decision == chaka::Decision::Allow) decision = 1;
    if (m.decision.decision == chaka::Decision::Block) decision = 2;
  }
  if (decision == 0) {
    unsure_card();
  } else {
    const uint16_t mark = color(0xFFFFFF);
    frame.fillRoundRect(X(12), Y(60), X(216), Y(168), 16, color(decision == 1 ? 0x0D7336 : 0xC81E1E));
    if (decision == 1) {
      // Lightning bolt.
      frame.fillTriangle(X(130), Y(83), X(94), Y(129), X(122), Y(129), mark);
      frame.fillTriangle(X(118), Y(119), X(146), Y(119), X(110), Y(165), mark);
    } else {
      // "No entry" sign.
      frame.fillArc(X(120), Y(124), 41, 31, 0, 360, mark);
      frame.drawWideLine(X(95), Y(99), X(145), Y(149), 5.0f, mark);
    }
    frame.setFont(&fonts::FreeSansBold18pt7b);
    frame.setTextDatum(textdatum_t::baseline_center);
    frame.setTextColor(mark);
    frame.drawString(decision == 1 ? "CHARGE" : "BLOCK", X(120), Y(208));
  }

  // Battery card: SoC from the bus; green fill only while charging is allowed.
  frame.fillRoundRect(X(12), Y(240), X(216), Y(68), 14, color(0x181C24));
  for (int t = 0; t < 2; ++t) frame.drawRoundRect(X(12) + t, Y(240) + t, X(216) - 2 * t, Y(68) - 2 * t, 14 - t, color(0x2E3646));
  const uint16_t batt = color(m.bms_alive ? 0xF4F6F8 : 0x94A0B4);
  for (int t = 0; t < 3; ++t) frame.drawRoundRect(X(26) + t, Y(256) + t, X(96) - 2 * t, Y(36) - 2 * t, 6 - t, batt);
  frame.fillRoundRect(X(122), Y(265), X(6), Y(18), 2, batt);
  char pct[8] = "--%";
  if (m.bms_alive) {
    const uint8_t soc = m.bms.soc_pct > 100 ? 100 : m.bms.soc_pct;
    if (soc > 0) frame.fillRoundRect(X(32), Y(262), X(84 * soc / 100), Y(24), 3, decision == 1 ? color(0x22C55E) : batt);
    snprintf(pct, sizeof(pct), "%u%%", soc);
  } else {
    frame.setFont(&fonts::FreeSansBold12pt7b);
    frame.setTextColor(batt);
    frame.drawString("?", X(74), Y(280));
  }
  frame.setFont(&fonts::FreeSansBold18pt7b);
  frame.setTextColor(batt);
  frame.drawString(pct, X(178), Y(283));
}
