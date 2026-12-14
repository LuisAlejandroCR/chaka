// clip_player.cpp: the state machine behind the car screen clips. See clip_player.h.
#include "clip_player.h"

namespace chaka {
namespace {

// The blackout takes a third of a second at 24 fps: the light of the last frame falls, then three black frames.
constexpr uint8_t kFade[] = {0, 0, 0, 12, 38, 76, 128, 190};  // read backwards
constexpr uint8_t kFadeSteps = sizeof(kFade);

// Intro, in hundredths of a second: when the name of the project comes and goes.
constexpr uint16_t kNameIn = 35, kNameFull = 55, kNameFade = 350, kNameOut = 380;

ClipId loop_of(Scene s) {
  return s == Scene::Auto ? ClipId::AutoLoop : s == Scene::Stop ? ClipId::StopLoop : s == Scene::Unsure ? ClipId::UnsureLoop : ClipId::HomeLoop;
}

// The scene where a clip ends. For a loop, its own.
Scene ends_at(ClipId c) {
  switch (c) {
    case ClipId::HomeToAuto: case ClipId::AutoLoop: case ClipId::StopToAuto: return Scene::Auto;
    case ClipId::AutoToStop: case ClipId::StopLoop: return Scene::Stop;
    case ClipId::ToUnsure: case ClipId::UnsureLoop: return Scene::Unsure;
    default: return Scene::Home;
  }
}

// What the words say, the same with clips and without them.
void put_words(const ClipInput& in, Shot& s) {
  s.word = true;
  s.take_over = in.take_over;
  s.seconds = in.take_over ? in.seconds : 0;
  s.raised = in.take_over && in.raised;
  s.flash = s.raised && in.flash;
  s.caption = in.caption;
}

bool is_loop(ClipId c) { return c == ClipId::HomeLoop || c == ClipId::AutoLoop || c == ClipId::StopLoop || c == ClipId::UnsureLoop; }

// The clip that joins two scenes. False: there is none, so it takes a blackout.
bool bridge(Scene from, const ClipInput& to, ClipId& c) {
  if (from == Scene::Home && to.scene == Scene::Auto) return c = ClipId::HomeToAuto, true;
  if (from == Scene::Auto && to.scene == Scene::Stop) return c = ClipId::AutoToStop, true;
  if (from == Scene::Auto && to.scene == Scene::Unsure) return c = ClipId::ToUnsure, true;
  if (from == Scene::Auto && to.scene == Scene::Home) return c = to.warning ? ClipId::Warning : ClipId::AutoToDriver, true;
  if (from == Scene::Stop && to.scene == Scene::Auto) return c = ClipId::StopToAuto, true;
  if (from == Scene::Stop && to.scene == Scene::Home) return c = ClipId::StopToDriver, true;
  return false;
}

}  // namespace

void read_decision(bool qnx_alive, bool decision_fresh, const TakeoverDecision& d, ClipInput& out) {
  out.scene = Scene::Unsure;
  out.warning = out.take_over = out.raised = false;
  out.seconds = 0;
  out.caption = Caption::GuardSilent;
  out.ends_intro = qnx_alive && decision_fresh;
  if (!out.ends_intro) return;
  if (d.decision == Takeover::Auto) {
    out.scene = Scene::Auto, out.caption = Caption::PathClear;
    return;
  }
  if (d.decision == Takeover::Stop) {
    out.scene = Scene::Stop, out.caption = Caption::ObstacleAhead;
    return;
  }
  out.take_over = d.decision == Takeover::TakeOver;
  out.seconds = out.take_over ? d.seconds_left : 0;
  out.raised = out.take_over && d.raised;
  out.scene = out.take_over ? Scene::Auto : Scene::Home;
  switch (d.reason) {
    case TakeoverReason::CarSilent: out.caption = Caption::CarSilent; break;
    case TakeoverReason::SensorMissing: out.caption = Caption::SensorMissing; break;
    case TakeoverReason::SensorsDisagree: out.caption = Caption::SensorsDisagree; break;
    case TakeoverReason::PilotSilent: out.caption = Caption::PilotSilent; break;
    case TakeoverReason::LowConfidence: out.caption = Caption::LowConfidence; break;
    case TakeoverReason::NobodyTook: out.caption = Caption::NobodyTook; break;
    default: out.caption = Caption::YouAreDriving; break;
  }
  out.warning = !out.take_over && out.caption != Caption::YouAreDriving;
}

void note_sensors(ClipInput& in, bool car_alive, uint8_t car_flags) {
  constexpr uint8_t kBoth = kLaserValid | kUltrasonicValid;
  if (!car_alive || (car_flags & kBoth) == kBoth || in.scene != Scene::Home || in.caption != Caption::YouAreDriving) return;
  in.caption = Caption::SensorMissing;
  in.warning = true;
}

void name_cause(ClipInput& in, bool decided_ever) {
  if (in.caption != Caption::GuardSilent) return;
  if (!decided_ever) {
    in.scene = Scene::Home;
    in.caption = !in.can_up ? Caption::WaitCan : !in.wifi_up ? Caption::WaitWifi : Caption::WaitQnx;
  } else if (!in.wifi_up) in.caption = Caption::NoWifi;
  else if (!in.qnx_up) in.caption = Caption::QnxLost;
}

Shot text_shot(const ClipInput& in) {
  Shot s;
  s.light = 0;
  put_words(in, s);
  return s;
}

bool Pulse::next(bool raised, uint8_t fps) {
  if (raised && !on_) at_ = fps / 2;
  on_ = raised;
  if (!raised) return false;
  const bool strong = at_ >= fps / 2;
  at_ = static_cast<uint8_t>((at_ + 1) % fps);
  return strong;
}

bool may_wait(const Shot& shown, const ClipInput& now) {
  if (!shown.word) return !now.ends_intro;  // only a note of the intro holds the intro
  return shown.caption == now.caption && shown.take_over == now.take_over && shown.raised == now.raised;
}

void ClipHealth::painted(const Shot& s, bool ok) {
  if (s.light == 0 || !good()) return;
  if (ok) {
    bad_ = 0;
    return;
  }
  if (bad_ > 0 && s.clip == clip_ && s.frame == frame_) return;
  clip_ = s.clip;
  frame_ = s.frame;
  ++bad_;
}

void ClipPlayer::restart() {
  play(ClipId::Intro);
  dark_ = 0;
  started_ = false;
}

void ClipPlayer::skip_intro() {
  play(ClipId::HomeLoop);
  dark_ = 1;  // one black step, and the scene of the input follows
  started_ = true;
}

// Leaves the scene where the running clip ends for the one QNX asks for.
void ClipPlayer::go(const ClipInput& in, bool may_leave) {
  const Scene here = ends_at(clip_);
  if (in.scene == here) return;
  ClipId c;
  if (!bridge(here, in, c)) dark_ = kFadeSteps;
  else if (may_leave) play(c);
}

void ClipPlayer::step(const ClipInput& in) {
  if (dark_ > 0) {
    if (--dark_ == 0) play(loop_of(in.scene));
    return;
  }
  const uint16_t n = pack_.count(clip_);
  if (clip_ == ClipId::Intro) {
    if (++frame_ >= n) play(ClipId::HomeLoop), go(in, true);
    return;
  }
  if (is_loop(clip_)) {
    frame_ = static_cast<uint16_t>((frame_ + 1) % n);
    go(in, pack_.exit_at(clip_, frame_));
    return;
  }
  // A clip between two scenes ends before anything else starts, unless it has more than a second left.
  if (++frame_ >= n) {
    play(loop_of(ends_at(clip_)));
    go(in, true);
  } else if (in.scene != ends_at(clip_) && n - frame_ > pack_.fps()) {
    dark_ = kFadeSteps;
  }
}

// Blinks once per second; Wi-Fi gains a piece every third of a second, like a phone looking for a network. The clock also
// runs during the intro, which plays without icons.
void ClipPlayer::put_icons(const ClipInput& in, Shot& s) {
  const uint32_t beat = beat_++;
  if (clip_ == ClipId::Intro) return;
  const uint32_t fps = pack_.fps();
  const uint8_t blink = beat % fps < fps / 2 ? 255 : kIconDim;
  s.can = in.can_up ? 255 : blink;
  s.qnx = in.qnx_up ? 255 : blink;
  s.wifi = in.wifi_up ? kWifiPieces : static_cast<uint8_t>(1 + beat * 3 / fps % kWifiPieces);
}

Shot ClipPlayer::next(const ClipInput& in) {
  if (in.ends_intro && clip_ == ClipId::Intro) skip_intro();
  if (started_) step(in);
  started_ = true;
  if (in.take_over) amber_ = true;
  else if (in.scene == Scene::Auto || (is_loop(clip_) && clip_ != ClipId::AutoLoop)) amber_ = false;

  Shot s;
  s.clip = clip_;
  s.frame = frame_;
  if (in.take_over) s.light = in.raised && in.flash ? kFlashLight : kWarnLight;
  if (dark_ > 0) s.light = kFade[dark_ - 1] < s.light ? kFade[dark_ - 1] : s.light;
  put_icons(in, s);
  if (clip_ != ClipId::Intro) {
    s.amber = amber_;
    put_words(in, s);
    return s;
  }
  const uint16_t t = static_cast<uint16_t>(100u * frame_ / pack_.fps());
  if (t > kNameIn && t < kNameOut) s.wordmark = t < kNameFull ? 255 * (t - kNameIn) / (kNameFull - kNameIn) : t > kNameFade ? 255 * (kNameOut - t) / (kNameOut - kNameFade) : 255;
  return s;
}

}  // namespace chaka
