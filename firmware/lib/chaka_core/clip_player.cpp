// clip_player.cpp: the state machine behind the car screen clips. See clip_player.h.
#include "clip_player.h"

namespace chaka {
namespace {

// The blackout takes a third of a second at 24 fps: the light of the last frame falls, then three black frames.
constexpr uint8_t kFade[] = {0, 0, 0, 12, 38, 76, 128, 190};  // read backwards
constexpr uint8_t kFadeSteps = sizeof(kFade);

// Intro, in hundredths of a second: planks 3, 6 and 8 hang alone in the air at these moments (clips.py, intro()).
constexpr uint16_t kHoldCan = 113, kHoldWifi = 173, kHoldQnx = 213;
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
  out.warning = false;
  out.caption = Caption::GuardSilent;
  if (!qnx_alive || !decision_fresh) return;
  if (d.decision == Takeover::Auto) {
    out.scene = Scene::Auto, out.caption = Caption::PathClear;
    return;
  }
  if (d.decision == Takeover::Stop) {
    out.scene = Scene::Stop, out.caption = Caption::ObstacleAhead;
    return;
  }
  if (d.decision != Takeover::Driver) return;
  out.scene = Scene::Home;
  switch (d.reason) {
    case TakeoverReason::CarSilent: out.caption = Caption::CarSilent; break;
    case TakeoverReason::SensorMissing: out.caption = Caption::SensorMissing; break;
    case TakeoverReason::SensorsDisagree: out.caption = Caption::SensorsDisagree; break;
    case TakeoverReason::PilotSilent: out.caption = Caption::PilotSilent; break;
    case TakeoverReason::LowConfidence: out.caption = Caption::LowConfidence; break;
    default: out.caption = Caption::YouAreDriving; break;
  }
  out.warning = out.caption != Caption::YouAreDriving;
}

bool may_wait(const Shot& shown, const ClipInput& now) { return !shown.word || shown.caption == now.caption; }

void ClipPlayer::restart() {
  play(ClipId::Intro);
  dark_ = 0;
  started_ = false;
  wait_ = Caption::None;
}

void ClipPlayer::skip_intro() {
  play(ClipId::HomeLoop);
  dark_ = 1;  // one black step, and the scene of the input follows
  started_ = true;
  wait_ = Caption::None;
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
    const uint32_t fps = pack_.fps();
    auto at = [fps](uint16_t hundredths) { return static_cast<uint16_t>((hundredths * fps + 50) / 100); };
    wait_ = Caption::None;
    if (in.scene == Scene::Unsure) {  // once a decision came there is nothing left to wait for
      if (frame_ == at(kHoldCan) && !in.can_up) wait_ = Caption::WaitCan;
      if (frame_ == at(kHoldWifi) && !in.wifi_up) wait_ = Caption::WaitWifi;
      if (frame_ == at(kHoldQnx) && !in.qnx_up) wait_ = Caption::WaitQnx;
    }
    if (wait_ != Caption::None) return;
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

Shot ClipPlayer::next(const ClipInput& in) {
  if (started_) step(in);
  started_ = true;

  Shot s;
  s.clip = clip_;
  s.frame = frame_;
  if (dark_ > 0) s.light = kFade[dark_ - 1];
  if (clip_ != ClipId::Intro) {
    s.word = true;
    s.caption = in.caption;
    return s;
  }
  const uint16_t t = static_cast<uint16_t>(100u * frame_ / pack_.fps());
  if (t >= kNameOut) {  // the name left: the words of QNX take its place as soon as there is a decision
    s.word = in.scene != Scene::Unsure;
    s.caption = s.word ? in.caption : Caption::None;
    return s;
  }
  if (t > kNameIn) s.wordmark = t < kNameFull ? 255 * (t - kNameIn) / (kNameFull - kNameIn) : t > kNameFade ? 255 * (kNameOut - t) / (kNameOut - kNameFade) : 255;
  s.caption = wait_;
  return s;
}

}  // namespace chaka
