// clip_frame.cpp: JPEG blocks to strips with the decoder that ships inside LovyanGFX, and the Inter words on top.
// With light 0 nothing is decoded: the strips are black, and the words stay.
#include "clip_frame.h"

#include <lgfx/utility/lgfx_tjpgd.h>
#include <string.h>

#include "inter_text.h"
#include "link_icons.h"
#include "strip.h"

namespace {

using chaka::Caption;

struct Job {
  const uint8_t* in;
  size_t left;
  const chaka::Shot* shot;
  bool swap_rb;
  const FrameMemory* mem;
  int which;
  chaka::Strip strip;
  StripSink sink;
  void* ctx;
};

const TextMask* cause_of(Caption c) {
  switch (c) {
    case Caption::YouAreDriving: return &kCauseYouAreDriving;
    case Caption::SensorsDisagree: return &kCauseSensorsDisagree;
    case Caption::CarSilent: return &kCauseCarSilent;
    case Caption::SensorMissing: return &kCauseSensorMissing;
    case Caption::PilotSilent: return &kCausePilotSilent;
    case Caption::LowConfidence: return &kCauseLowConfidence;
    case Caption::PathClear: return &kCausePathClear;
    case Caption::ObstacleAhead: return &kCauseObstacleAhead;
    case Caption::GuardSilent: return &kCauseGuardSilent;
    case Caption::WaitCan: return &kCauseWaitCan;
    case Caption::WaitWifi: return &kCauseWaitWifi;
    case Caption::WaitQnx: return &kCauseWaitQnx;
    case Caption::NoWifi: return &kCauseNoWifi;
    case Caption::QnxLost: return &kCauseQnxLost;
    case Caption::NobodyTook: return &kCauseNobodyTook;
    case Caption::None: break;
  }
  return nullptr;
}

// Each cause belongs to one scene, so it also names the word. Except TAKE OVER, which has the causes of DRIVER.
const TextMask& word_of(const chaka::Shot& s) {
  if (s.take_over) return kWordTakeOver;
  switch (s.caption) {
    case Caption::PathClear: return kWordAuto;
    case Caption::ObstacleAhead: return kWordStop;
    case Caption::GuardSilent: case Caption::NoWifi: case Caption::QnxLost: return kWordUnsure;
    default: return kWordDriver;
  }
}

void paint(Job& j, const TextMask& m, int x, int y, uint8_t opacity, uint32_t rgb) {
  chaka::strip_mask(j.strip, m.bits, x + m.dx, y + m.dy, m.w, m.h, rgb, opacity, j.swap_rb);
}

void text(Job& j, const TextMask& m, int x, int y, uint8_t opacity) { paint(j, m, x, y, opacity, m.rgb); }

// The seconds left: a number inside a ring that loses one piece with each. Black on a full amber disc in the strong half
// of the pulse, which is what the corner of the eye catches.
void countdown(Job& j) {
  constexpr int kX = 246, kY = 99;                  // center of the ring, under the link icons
  constexpr int kFigureH = 52, kFigureGap = 5;
  constexpr uint8_t kGone = 50, kShade = 190;       // opacity of a second that passed, and of the dark disc behind the ring
  constexpr uint8_t kPieces = sizeof(kRingPiece) / sizeof(kRingPiece[0]);
  const chaka::Shot& s = *j.shot;
  paint(j, kRingDisc[1], kX, kY, kShade, 0);
  if (s.flash) text(j, kRingDisc[0], kX, kY, 255);
  for (uint8_t i = 0; i < kPieces; ++i) text(j, kRingPiece[i], kX, kY, i < s.seconds ? 255 : kGone);
  const uint8_t n = s.seconds < 99 ? s.seconds : 99;
  const TextMask &tens = kFigure[n / 10], &ones = kFigure[n % 10];
  int x = kX - (n < 10 ? ones.w : tens.w + kFigureGap + ones.w) / 2;
  const uint32_t rgb = s.flash ? 0 : ones.rgb;
  if (n >= 10) paint(j, tens, x, kY + kFigureH / 2, 255, rgb), x += tens.w + kFigureGap;
  paint(j, ones, x, kY + kFigureH / 2, 255, rgb);
}

// The masks carry their place on the screen. CAN and QNX blink; Wi-Fi fills from the dot up.
void icons(Job& j) {
  const chaka::Shot& s = *j.shot;
  if (s.can) text(j, kIconCan, 0, 0, s.can);
  if (s.qnx) text(j, kIconQnx, 0, 0, s.qnx);
  for (uint8_t i = 0; s.wifi && i < chaka::kWifiPieces; ++i) text(j, kIconWifi[i], 0, 0, i < s.wifi ? 255 : chaka::kIconDim);
}

// The strip is complete: the words and the icons go over it, it is sent, and the other buffer takes the next lines.
void finish_strip(Job& j) {
  const chaka::Shot& s = *j.shot;
  if (s.wordmark) text(j, kName, (j.strip.w - kName.w) / 2 - kName.dx, 34 + kName.h / 2, s.wordmark);
  if (s.word) text(j, word_of(s), 14, 210, 255);
  if (const TextMask* cause = cause_of(s.caption)) text(j, *cause, 15, 229, 255);
  if (s.seconds) countdown(j);
  icons(j);
  j.sink(j.ctx, j.strip.px, static_cast<size_t>(j.strip.w) * j.strip.h);
  j.which ^= 1;
  j.strip.px = j.mem->strip[j.which];
  j.strip.top += kStripLines;
}

uint32_t read_jpeg(void* ctx, uint8_t* out, uint32_t n) {
  Job& j = *static_cast<Job*>(ctx);
  if (n > j.left) n = static_cast<uint32_t>(j.left);
  if (out) memcpy(out, j.in, n);
  j.in += n;
  j.left -= n;
  return n;
}

uint32_t put_block(void* ctx, void* rgb, JRECT* r) {
  Job& j = *static_cast<Job*>(ctx);
  if (static_cast<int>(r->top) >= j.strip.top + kStripLines) finish_strip(j);
  chaka::strip_block(j.strip, static_cast<const uint8_t*>(rgb), r->left, r->top, r->right - r->left + 1, r->bottom - r->top + 1, j.shot->light,
                     j.swap_rb, j.shot->amber);
  return 1;
}

}  // namespace

int paint_frame(const chaka::ClipPack& pack, const chaka::Shot& shot, bool swap_rb, const FrameMemory& mem, StripSink sink, void* ctx) {
  Job j = {nullptr, 0, &shot, swap_rb, &mem, 0, {mem.strip[0], kFrameW, kStripLines, 0}, sink, ctx};
  if (shot.light == 0) {
    while (j.strip.top < kFrameH) {
      chaka::strip_fill(j.strip, 0);
      finish_strip(j);
    }
    return 0;
  }
  j.in = pack.jpeg(shot.clip, shot.frame, j.left);
  if (!j.in) return -1;
  lgfxJdec dec;
  JRESULT e = lgfx_jd_prepare(&dec, read_jpeg, mem.pool, kJpegPoolLen, &j);
  if (e != JDR_OK) return e;
  if (dec.width != kFrameW || dec.height != kFrameH) return JDR_FMT2;
  e = lgfx_jd_decomp(&dec, put_block, 0);
  if (e != JDR_OK) return e;
  finish_strip(j);
  return 0;
}
