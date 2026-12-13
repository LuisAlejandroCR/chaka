// announce.h: which state the gateway announces on its speaker, and when a change is worth a tone.
// Pure logic (no Arduino): AUTO / STOP / TAKE OVER / DRIVER, UNSURE without a decision and "QNX lost" once the link was up and
// dropped. A change is announced only after it holds, so a stale frame does not beep. These names go to the serial
// port; spoken() gives the one the speaker says.
#pragma once

#include <stdint.h>

#include "takeover_frames.h"

namespace chaka {

enum class Announce : uint8_t { Unsure = 0, Lost = 1, Auto = 2, Stop = 3, Driver = 4, TakeOver = 5 };

constexpr uint8_t kAnnounceCount = 6;

// Lost wins: once QNX was seen and is gone, nothing it said earlier counts.
Announce announce_state(bool qnx_alive, bool qnx_ever, bool decision_fresh, Takeover d);

const char* announce_name(Announce a);

// What the speaker says for a state, the same word as the screen. Until QNX decides for the first time the person is at the
// wheel, so it is DRIVER; after that, losing the decision or the link is UNSURE.
Announce spoken(Announce a, bool decided_ever);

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
