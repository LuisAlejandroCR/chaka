// sounds.cpp: the notes, the names and the rules of sounds.h.
#include "sounds.h"

#include <string.h>

namespace chaka {
namespace {

// One note per landing. They are as short as a knock on wood, because the picture stands still meanwhile: see kPaintGapMs.
constexpr Note kPiece1[] = {{440, 45}}, kPiece2[] = {{554, 45}}, kPiece3[] = {{659, 45}};
constexpr Note kWait[] = {{330, 150}, {0, 150}, {415, 190}};
// They go on up from the notes of the animation.
constexpr Note kLink1[] = {{740, 60}}, kLink2[] = {{880, 60}}, kLink3[] = {{1109, 60}};

// Rising = AUTO, low = STOP, two equal = DRIVER, three that fall = UNSURE. TAKE OVER is three quick high notes; once it asks
// harder, and when it insists, four quicker ones a fifth above. Both are short: the picture waits.
constexpr Note kAuto[] = {{660, 80}, {0, 25}, {990, 120}};
constexpr Note kStop[] = {{330, 260}};
constexpr Note kDriver[] = {{770, 110}, {0, 60}, {770, 110}};
constexpr Note kUnsure[] = {{880, 90}, {0, 25}, {660, 90}, {0, 25}, {440, 160}};
constexpr Note kTakeOver[] = {{1047, 70}, {0, 30}, {1047, 70}, {0, 30}, {1047, 70}};
constexpr Note kHarder[] = {{1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}};

template <uint8_t N>
constexpr Tune tune(const Note (&notes)[N], bool soft) { return {notes, N, soft}; }

// In the order of Sound.
constexpr Tune kTunes[kSoundCount] = {
    {nullptr, 0, false}, tune(kPiece1, true), tune(kPiece2, true), tune(kPiece3, true), tune(kWait, true), tune(kLink1, true), tune(kLink2, true),
    tune(kLink3, true), tune(kAuto, false), tune(kStop, false), tune(kDriver, false), tune(kUnsure, false), tune(kTakeOver, false), tune(kHarder, false)};
constexpr const char* kSoundNames[kSoundCount] = {"none", "piece1", "piece2", "piece3", "wait", "link1", "link2",
                                                  "link3", "auto", "stop", "driver", "unsure", "takeover", "harder"};
constexpr const char* kPhraseNames[kPhraseCount] = {"none", "say-takeover", "say-lost", "say-auto", "say-stop", "say-driver"};

// The frames of the intro clip where the second, the fifth and the last plank land, at 24 per second.
constexpr int kLandings[] = {27, 42, 56};
constexpr uint8_t kPieces = sizeof(kLandings) / sizeof(kLandings[0]);

constexpr uint32_t kStartApartMs = 800;  // a link that arrives is not one more note of the animation

uint8_t find(const char* const* names, uint8_t count, const char* name) {
  for (uint8_t i = 1; i < count; ++i) {
    if (strcmp(names[i], name) == 0) return i;
  }
  return 0;
}

}  // namespace

Tune tune_of(Sound s) { return kTunes[static_cast<uint8_t>(s)]; }

Sound sound_of(Announce a) {
  switch (a) {
    case Announce::Auto: return Sound::Auto;
    case Announce::Stop: return Sound::Stop;
    case Announce::Driver: return Sound::Driver;
    case Announce::TakeOver: return Sound::TakeOver;
    default: return Sound::Unsure;
  }
}

Sound sound_of(Alarm a) {
  switch (a) {
    case Alarm::Warn: return Sound::TakeOver;
    case Alarm::Harder: case Alarm::Insist: return Sound::Harder;
    case Alarm::Lost: return Sound::Unsure;
    case Alarm::Quiet: break;
  }
  return Sound::None;
}

float note_level(bool soft, uint32_t at, uint32_t samples, uint32_t rate) {
  const uint32_t rise = rate / 200;  // 5 ms
  if (at >= samples) return 0;
  if (at < rise) return static_cast<float>(at) / rise;
  if (soft) {
    const float left = static_cast<float>(samples - at) / (samples - rise);
    return left * left;
  }
  return samples - at < rise ? static_cast<float>(samples - at) / rise : 1.0f;
}

Phrase phrase_of(Announce a) {
  switch (a) {
    case Announce::Auto: return Phrase::AutopilotOn;
    case Announce::Stop: return Phrase::Stopped;
    case Announce::Driver: return Phrase::YouAreDriving;
    case Announce::TakeOver: return Phrase::TakeOver;
    default: return Phrase::ConnectionLost;
  }
}

Phrase phrase_after(Alarm a, uint8_t i) {
  if (a == Alarm::Lost && i < 2) return i == 0 ? Phrase::ConnectionLost : Phrase::TakeOver;
  return (a == Alarm::Warn || a == Alarm::Harder) && i == 0 ? Phrase::TakeOver : Phrase::None;
}

const char* sound_name(Sound s) { return kSoundNames[static_cast<uint8_t>(s)]; }
const char* phrase_name(Phrase p) { return kPhraseNames[static_cast<uint8_t>(p)]; }
Sound sound_named(const char* name) { return static_cast<Sound>(find(kSoundNames, kSoundCount, name)); }
Phrase phrase_named(const char* name) { return static_cast<Phrase>(find(kPhraseNames, kPhraseCount, name)); }

Sound StartSounds::play(Sound s, uint32_t now_ms) {
  sounded_ = true;
  at_ms_ = now_ms;
  return s;
}

Sound StartSounds::next(const StartView& v, uint32_t now_ms) {
  if (v.intro_frame < frame_) pieces_ = 0;  // the animation ended, or it starts again
  frame_ = v.intro_frame;
  const bool up[] = {v.can_up, v.wifi_up, v.qnx_up};
  for (int i = 0; i < 3; ++i) {
    if (up[i] && !seen_[i]) seen_[i] = true, ++arrived_;
  }
  if (v.alarm) {
    links_ += arrived_;
    arrived_ = 0;
    waited_ = true;
    return Sound::None;
  }
  if (frame_ >= 0 && pieces_ < kPieces) {
    if (frame_ < kLandings[pieces_]) return Sound::None;
    while (pieces_ < kPieces && frame_ >= kLandings[pieces_]) ++pieces_;
    return play(static_cast<Sound>(static_cast<uint8_t>(Sound::Piece1) + pieces_ - 1), now_ms);
  }
  if (sounded_ && now_ms - at_ms_ < kStartApartMs) return Sound::None;
  if (arrived_ > 0) {
    --arrived_;
    return play(static_cast<Sound>(static_cast<uint8_t>(Sound::Link1) + links_++), now_ms);
  }
  if (frame_ >= 0 || waited_) return Sound::None;
  waited_ = true;
  return seen_[0] && seen_[1] && seen_[2] ? Sound::None : play(Sound::Wait, now_ms);
}

}  // namespace chaka
