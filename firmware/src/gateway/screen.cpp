// screen.cpp: full-frame drawing into a PSRAM sprite, pushed in one go (no flicker). Every position is derived
// from the sprite width and height, never from fixed pixel numbers, so a rotation change does not break it.
#include "screen.h"

#include <stdio.h>

#include "lgfx_panel.h"
#include "pins.h"

namespace {

PanelLGFX lcd;
LGFX_Sprite frame(&lcd);

// High-contrast palette from the box (paygenti memory): text contrast >= 4.5:1 on each fill.
constexpr uint32_t kGreen = 0x15803D;   // white text, ~5:1
constexpr uint32_t kRed = 0xB91C1C;     // white text, ~6:1
constexpr uint32_t kYellow = 0xFACC15;  // near-black text, ~12:1
constexpr uint32_t kInk = 0x111827;
constexpr uint32_t kPaper = 0xF9FAFB;
constexpr uint32_t kMuted = 0x6B7280;
constexpr uint32_t kBar = 0x1F2937;

}  // namespace

bool Screen::begin() {
  swap_rb_ = pins::DISPLAY_SWAP_RB;
  lcd.init();
  lcd.setRotation(pins::DISPLAY_ROTATION);
  frame.setColorDepth(16);
  frame.setPsram(true);
  ok_ = frame.createSprite(lcd.width(), lcd.height()) != nullptr;
  if (!ok_) {
    lcd.fillScreen(TFT_RED);
    lcd.setTextColor(TFT_WHITE);
    lcd.drawString("DISPLAY ERROR: no PSRAM sprite", 4, 4);
  }
  return ok_;
}

void Screen::set_rotation(int r) {
  lcd.setRotation(r & 7);
  if (ok_) {
    frame.deleteSprite();
    ok_ = frame.createSprite(lcd.width(), lcd.height()) != nullptr;
  }
}

void Screen::set_invert(bool on) { lcd.invertDisplay(on); }
void Screen::set_swap_rb(bool on) { swap_rb_ = on; }

uint32_t Screen::color(uint32_t rgb) const {
  uint8_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
  if (swap_rb_) {
    const uint8_t t = r;
    r = b;
    b = t;
  }
  return lgfx::color565(r, g, b);
}

void Screen::draw(const ScreenModel& m) {
  if (!ok_) return;
  const int W = frame.width();
  const int H = frame.height();
  const int pad = W / 40;
  const int bar_h = H * 13 / 100;
  const int panel_y = bar_h;
  const int panel_h = H * 47 / 100;
  const int info_y = panel_y + panel_h;
  char buf[64];

  frame.fillScreen(color(kPaper));

  // Top bar: name and where QNX must send its HELLO.
  frame.fillRect(0, 0, W, bar_h, color(kBar));
  frame.setTextColor(color(0xFFFFFF));
  frame.setFont(&fonts::FreeSansBold9pt7b);
  frame.setTextDatum(textdatum_t::middle_left);
  frame.drawString("chaka  CAN > QNX", pad, bar_h / 2);
  frame.setFont(&fonts::Font2);
  frame.setTextDatum(textdatum_t::middle_right);
  if (m.wifi_up) snprintf(buf, sizeof(buf), "%s:%u", m.ip, m.udp_port);
  else snprintf(buf, sizeof(buf), "Wi-Fi off");
  frame.drawString(buf, W - pad, bar_h / 2);

  // Decision panel: only what QNX said, and only while it is fresh.
  uint32_t fill = kYellow, ink = kInk;
  const char* title = "NO DECISION";
  const char* why = !m.qnx_alive ? chaka::reason_name(chaka::Reason::GatewayLost) : "waiting for QNX";
  if (m.qnx_alive && m.decision_fresh) {
    why = chaka::reason_name(m.decision.reason);
    switch (m.decision.decision) {
      case chaka::Decision::Allow: fill = kGreen; ink = 0xFFFFFF; title = "CHARGE ALLOWED"; break;
      case chaka::Decision::Block: fill = kRed; ink = 0xFFFFFF; title = "CHARGE BLOCKED"; break;
      case chaka::Decision::Unknown: break;
    }
  }
  frame.fillRect(0, panel_y, W, panel_h, color(fill));
  frame.setTextColor(color(ink));
  frame.setTextDatum(textdatum_t::middle_center);
  frame.setFont(&fonts::FreeSansBold18pt7b);
  frame.drawString(title, W / 2, panel_y + panel_h * 2 / 5);
  frame.setFont(&fonts::FreeSans9pt7b);
  frame.drawString(why, W / 2, panel_y + panel_h * 4 / 5);

  // Info: BMS on the left, QNX and the bus on the right.
  const int col2 = W / 2 + pad;
  const int line = (H - info_y) / 4;
  int y = info_y + line / 2;
  frame.setTextDatum(textdatum_t::middle_left);
  frame.setFont(&fonts::FreeSansBold9pt7b);
  frame.setTextColor(color(kInk));
  frame.drawString("BMS", pad, y);
  frame.drawString("QNX", col2, y);
  frame.setFont(&fonts::Font2);

  y += line;
  if (m.bms_alive) {
    snprintf(buf, sizeof(buf), "%s  SoC %u%%", chaka::bms_state_name(m.bms.state), m.bms.soc_pct);
    frame.setTextColor(color(kInk));
  } else if (m.bms_ever) {
    snprintf(buf, sizeof(buf), "SILENT %lu.%lu s", (unsigned long)(m.bms_age_ms / 1000),
             (unsigned long)(m.bms_age_ms % 1000 / 100));
    frame.setTextColor(color(kRed));
  } else {
    snprintf(buf, sizeof(buf), "never heard");
    frame.setTextColor(color(kMuted));
  }
  frame.drawString(buf, pad, y);
  frame.setTextColor(color(m.qnx_alive ? kGreen : kRed));
  frame.drawString(m.qnx_alive ? "link ok" : "no link", col2, y);

  y += line;
  frame.setTextColor(color(m.bms_alive ? kInk : kMuted));
  snprintf(buf, sizeof(buf), "%u.%u V  %d.%u A  %d C", m.bms.pack_dv / 10, m.bms.pack_dv % 10, m.bms.current_da / 10,
           (unsigned)(m.bms.current_da < 0 ? -m.bms.current_da : m.bms.current_da) % 10, m.bms.max_temp_c);
  frame.drawString(buf, pad, y);
  const char* bus = m.bus == chaka::BusState::Running ? "bus ok" : m.bus == chaka::BusState::BusOff ? "BUS OFF"
                                                                                                    : "bus ...";
  frame.setTextColor(color(m.bus == chaka::BusState::Running ? kInk : kRed));
  snprintf(buf, sizeof(buf), "%s  tec %u rec %u", bus, m.tec, m.rec);
  frame.drawString(buf, col2, y);

  frame.pushSprite(0, 0);
}
