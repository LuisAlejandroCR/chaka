// announce.h: which state the gateway announces on its speaker, and when a change is worth a tone.
// Pure logic (no Arduino): the same reading as the screen card (AUTO / STOP / DRIVER in the takeover demo, CHARGE /
// BLOCK in the battery demo, UNSURE in both) plus "QNX lost" once the link was up and dropped. A change is announced only after it holds, so a stale frame does not beep.
#pragma once

#include <stdint.h>

#include "demo_frames.h"
#include "takeover_frames.h"

namespace chaka {

enum class Announce : uint8_t { Unsure = 0, Charge = 1, Block = 2, Lost = 3, Auto = 4, Stop = 5, Driver = 6 };

constexpr uint8_t kAnnounceCount = 7;

// Lost wins: once QNX was seen and is gone, nothing it said earlier counts.
Announce announce_state(bool qnx_alive, bool qnx_ever, bool decision_fresh, Decision d);
Announce announce_state(bool qnx_alive, bool qnx_ever, bool decision_fresh, Takeover d);

const char* announce_name(Announce a);

// Reports a new state once it held for hold_ms. The first state seen is the baseline and is never reported,
// so power-on is silent.
class AnnounceDebounce {
 public:
  explicit AnnounceDebounce(uint32_t hold_ms) : hold_ms_(hold_ms) {}
  // True once per settled change; out is the new state.
  bool update(Announce a, uint32_t now_ms, Announce& out);
  Announce current() const { return settled_; }

 private:
  uint32_t hold_ms_;
  bool started_ = false;
  Announce settled_ = Announce::Unsure;
  Announce pending_ = Announce::Unsure;
  uint32_t pending_since_ = 0;
};

}  // namespace chaka
