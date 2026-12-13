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

static bool insists(Alarm a) { return a == Alarm::Insist || a == Alarm::Lost; }

Alarm AlarmRule::update(Announce now, Announce settled, const TakeoverDecision& d, uint32_t now_ms) {
  constexpr uint32_t kPressMs = 500;  // QNX answers a press well within this
  const bool silent = now == Announce::Unsure || now == Announce::Lost;
  if (silent && settled != Announce::Unsure && settled != Announce::Lost) return level_;
  driving_ = !silent && now != Announce::Driver;
  if (driving_) {
    unanswered_ = true;
    nobody_took_ = false;
    return level_ = now != Announce::TakeOver ? Alarm::Quiet : d.raised ? Alarm::Harder : Alarm::Warn;
  }
  if (!silent) {
    // A car that lost QNX takes the control by itself, and QNX calls that a driver too: it does not end the insisting.
    const bool person = d.reason == TakeoverReason::DriverTook || d.reason == TakeoverReason::None;
    if (person && (!insists(level_) || nobody_took_)) unanswered_ = false;
    if (!insists(level_) && press_seen_ && now_ms - press_ms_ < kPressMs) unanswered_ = false;
    const bool nobody = d.reason == TakeoverReason::NobodyTook;
    if (nobody && !nobody_took_) unanswered_ = true;  // also when this box was reset meanwhile
    nobody_took_ = nobody;
  }
  return level_ = !unanswered_ ? Alarm::Quiet : silent || d.reason == TakeoverReason::CarSilent ? Alarm::Lost : Alarm::Insist;
}

void AlarmRule::pressed(uint32_t now_ms) {
  press_seen_ = true;
  press_ms_ = now_ms;
  if (!insists(level_)) return;
  unanswered_ = false;
  level_ = Alarm::Quiet;
}

void AlarmRule::car_asks(DriverRequest r, uint32_t now_ms) {
  if (r == DriverRequest::GiveBack || (r == DriverRequest::Take && driving_)) pressed(now_ms);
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
