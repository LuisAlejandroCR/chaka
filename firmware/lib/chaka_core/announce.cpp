// announce.cpp: the announced state of the gateway, the hold before a change is announced, and the tone that repeats.
// See announce.h. Only a fresh QNX decision has a name, everything else is UNSURE.
#include "announce.h"

namespace chaka {

Announce announce_state(bool qnx_alive, bool qnx_ever, bool decision_fresh, Takeover d) {
  if (!qnx_alive) return qnx_ever ? Announce::Lost : Announce::Unsure;
  if (!decision_fresh) return Announce::Unsure;
  if (d == Takeover::Auto) return Announce::Auto;
  if (d == Takeover::TakeOver) return Announce::TakeOver;
  return d == Takeover::Stop ? Announce::Stop : Announce::Driver;
}

const char* announce_name(Announce a) {
  switch (a) {
    case Announce::Unsure: return "UNSURE";
    case Announce::Lost: return "QNX LOST";
    case Announce::Auto: return "AUTO";
    case Announce::Stop: return "STOP";
    case Announce::Driver: return "DRIVER";
    case Announce::TakeOver: return "TAKE OVER";
  }
  return "?";
}

Announce spoken(Announce a, bool decided_ever) {
  if (a != Announce::Unsure && a != Announce::Lost) return a;
  return decided_ever ? Announce::Unsure : Announce::Driver;
}

bool AnnounceDebounce::update(Announce a, uint32_t now_ms, Announce& out) {
  if (!started_) {
    started_ = true;
    settled_ = pending_ = a;
    return false;
  }
  if (a != pending_) {
    pending_ = a;
    pending_since_ = now_ms;
  }
  if (pending_ == settled_ || now_ms - pending_since_ < hold_ms_) return false;
  settled_ = pending_;
  out = settled_;
  return true;
}

const char* alarm_name(Alarm a) {
  switch (a) {
    case Alarm::Quiet: return "quiet";
    case Alarm::Warn: return "warn";
    case Alarm::Harder: return "harder";
    case Alarm::Insist: return "insist";
    case Alarm::Lost: return "lost";
  }
  return "?";
}

// The reasons of a DRIVER that a person asked for, or that has none to tell.
static bool person_took(TakeoverReason r) { return r == TakeoverReason::DriverTook || r == TakeoverReason::None; }

bool AlarmRule::car_is(uint8_t flag, uint32_t now_ms) const {
  constexpr uint32_t kCarMs = 500;  // a frame every 100 ms
  return (car_flags_ & flag) && now_ms - car_ms_ < kCarMs;
}

Alarm AlarmRule::update(Announce now, const TakeoverDecision& d, uint32_t now_ms) {
  constexpr uint32_t kLateMs = 300;
  constexpr uint32_t kTookMs = 500;  // the car repeats the request, and QNX answers it well within this
  // The car did not hear what QNX said, and it has stopped: the same as no decision, and this is not just a late one.
  const bool alone = now != Announce::Driver && car_is(kAsksByItself, now_ms);
  const bool silent = now == Announce::Unsure || now == Announce::Lost;
  if (silent && !silent_) silent_since_ = now_ms;
  silent_ = silent;
  if (silent && !alone && now_ms - silent_since_ < kLateMs) return level_;
  const bool lost = silent || alone;
  if (!lost && now != Announce::Driver) {
    unanswered_ = known_ = true;
    nobody_took_ = false;
    return level_ = now != Announce::TakeOver ? Alarm::Quiet : d.raised ? Alarm::Harder : Alarm::Warn;
  }
  if (!lost) {
    if (d.reason != TakeoverReason::CarSilent) known_ = true;
    // Who was called and has not come yet is not there because a fault ends.
    const bool insists = level_ == Alarm::Insist || level_ == Alarm::Lost;
    if (person_took(d.reason) && !by_itself_ && (!insists || nobody_took_)) unanswered_ = false;
    const bool nobody = d.reason == TakeoverReason::NobodyTook;
    if (nobody && !nobody_took_) unanswered_ = true;  // also when this box was reset meanwhile
    nobody_took_ = nobody;
  }
  if (took_ && now_ms - took_ms_ < kTookMs) unanswered_ = false;  // whatever QNX gives as the cause, or if it is gone
  return level_ = !unanswered_ ? Alarm::Quiet : lost || d.reason == TakeoverReason::CarSilent ? Alarm::Lost : Alarm::Insist;
}

void AlarmRule::pressed() {
  if (level_ != Alarm::Insist && level_ != Alarm::Lost) return;  // it answers what has happened, not what comes
  unanswered_ = false;
  level_ = Alarm::Quiet;
}

void AlarmRule::car_says(const CarStatus& car, uint32_t now_ms) {
  car_flags_ = car.flags;
  car_ms_ = now_ms;
  if (car.driver == DriverRequest::None) return;
  if (car.flags & kAsksByItself) {
    by_itself_ = true;
    // It only asks after it has heard QNX, and that was through this box: so the box was reset, and the autopilot may have
    // had the car. Nobody can tell, and then somebody has to come.
    if (!known_) unanswered_ = known_ = true;
    return;
  }
  by_itself_ = false;
  known_ = true;
  took_ = car.driver == DriverRequest::Take;
  if (took_) took_ms_ = now_ms, unanswered_ = false;
  pressed();
}

bool AlarmRule::shows(TakeoverDecision& d, uint32_t now_ms) const {
  if (d.decision != Takeover::Driver) return !car_is(kAsksByItself, now_ms);
  if (unanswered_) {
    if (person_took(d.reason)) d.reason = TakeoverReason::NobodyTook;
  } else if (car_is(kBlockedByHand, now_ms) && d.reason != TakeoverReason::NobodyTook && d.reason != TakeoverReason::CarSilent) {
    d.decision = Takeover::Stop;
    d.reason = TakeoverReason::Obstacle;
  }
  return true;
}

bool AlarmBeat::due(Alarm a, uint32_t now_ms) {
  if (a == Alarm::Quiet) {
    sounded_ = a;
    return false;
  }
  const uint32_t every = a == Alarm::Warn ? kWarnEveryMs : a == Alarm::Harder ? kHarderEveryMs : kInsistEveryMs;
  if (sounded_ != Alarm::Quiet && now_ms - at_ms_ < (a == sounded_ ? every : kAlarmApartMs)) return false;
  first_ = a != sounded_;
  sounded_ = a;
  at_ms_ = now_ms;
  return true;
}

}  // namespace chaka
