// announce.cpp: the announced state of the gateway and the hold before a change is announced.
// See announce.h. Mirrors the screen card: only a fresh QNX decision is CHARGE or BLOCK, everything else UNSURE.
#include "announce.h"

namespace chaka {

Announce announce_state(bool qnx_alive, bool qnx_ever, bool decision_fresh, Decision d) {
  if (!qnx_alive) return qnx_ever ? Announce::Lost : Announce::Unsure;
  if (!decision_fresh) return Announce::Unsure;
  if (d == Decision::Allow) return Announce::Charge;
  if (d == Decision::Block) return Announce::Block;
  return Announce::Unsure;
}

const char* announce_name(Announce a) {
  switch (a) {
    case Announce::Unsure: return "UNSURE";
    case Announce::Charge: return "CHARGE";
    case Announce::Block: return "BLOCK";
    case Announce::Lost: return "QNX LOST";
  }
  return "?";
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
