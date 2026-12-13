// announce.cpp: the announced state of the gateway and the hold before a change is announced.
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

}  // namespace chaka
