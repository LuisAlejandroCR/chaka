// announce.h: which state the gateway announces on its speaker, when a change is worth a tone, and when a tone repeats
// until a person answers.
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

// The tone that repeats. Warn: TAKE OVER. Harder: the same, after a few seconds without an answer; QNX says when. Insist:
// the autopilot no longer has the car and nobody has answered. Lost: the same, because a link is gone: QNX, the Wi-Fi or the CAN.
enum class Alarm : uint8_t { Quiet = 0, Warn = 1, Harder = 2, Insist = 3, Lost = 4 };

const char* alarm_name(Alarm a);

// Decides the alarm from what QNX says and from the button. It only follows: TAKE OVER is the warning, and it ends when
// the frames say who has the car. Insisting starts when the autopilot loses the car and nobody took it: the warning ran
// out, or something failed that QNX does not warn about (no link, no car on the bus, no sensor).
class AlarmRule {
 public:
  // now: the state at this moment. settled: the one that held, from AnnounceDebounce; one late decision is not a lost link.
  Alarm update(Announce now, Announce settled, const TakeoverDecision& d, uint32_t now_ms);
  // A button was pressed, here or in the car: somebody is there, so it stops insisting. A warning goes on, because the
  // autopilot still drives.
  void pressed(uint32_t now_ms);
  // The button of the car, as its frames tell it. A Take is a press only while the autopilot has the car: when the car does
  // not hear QNX it asks for it by itself.
  void car_asks(DriverRequest r, uint32_t now_ms);
  Alarm level() const { return level_; }

 private:
  Alarm level_ = Alarm::Quiet;
  bool driving_ = false;      // the autopilot has the car, and QNX said it just now
  bool unanswered_ = false;   // it had the car, and no person has taken it since
  bool nobody_took_ = false;  // QNX itself said so, so it will also say who answers
  bool press_seen_ = false;
  uint32_t press_ms_ = 0;
};

// How often each alarm sounds, from the start of one tone to the next. Warn is a little over two seconds so that its third
// tone never falls on the moment, four seconds in, when the warning gets harder.
constexpr uint32_t kWarnEveryMs = 2200, kHarderEveryMs = 1000, kInsistEveryMs = 3000;
constexpr uint32_t kAlarmApartMs = 600;  // a new alarm does not wait for its turn, but two tones never run together

class AlarmBeat {
 public:
  bool due(Alarm a, uint32_t now_ms);  // true: play it now
  bool first() const { return first_; }  // the last one that was due is the first of its alarm: the phrase follows it

 private:
  Alarm sounded_ = Alarm::Quiet;
  bool first_ = false;
  uint32_t at_ms_ = 0;
};

}  // namespace chaka
