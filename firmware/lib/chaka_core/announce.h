// announce.h: which state the gateway shows and announces, when a change is worth a tone, and when a tone repeats until a
// person answers.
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

// Decides the alarm from what QNX and the car say, and from the button. It only follows: TAKE OVER is the warning, and it
// ends when the frames say who has the car. Insisting starts when the autopilot loses the car and nobody took it: the
// warning ran out, or something failed that QNX does not warn about (no link, no car on the bus, no sensor). A car that
// loses QNX stops, and asks for the driver by itself: QNX then says "driver took over", but no person did.
class AlarmRule {
 public:
  // now: what QNX says at this moment. One late decision is not a lost link: the silence has to hold for kLateMs.
  Alarm update(Announce now, const TakeoverDecision& d, uint32_t now_ms);
  // The button of the box: somebody is there, so it stops insisting. A warning goes on, because the autopilot still drives.
  void pressed();
  void car_says(const CarStatus& car, uint32_t now_ms);  // every frame of the car: its button, and how it stands
  // What the box shows for a decision, so that it says the same as the car. False: none, the car no longer hears QNX.
  //   DRIVER that no person took  -> its cause is "nobody took over"
  //   DRIVER, and the car holds the wheels of that person for an obstacle -> STOP. It hides no call and no lost link.
  bool shows(TakeoverDecision& d, uint32_t now_ms) const;
  Alarm level() const { return level_; }

 private:
  bool car_is(uint8_t flag, uint32_t now_ms) const;  // in its last frame, if that one is fresh
  Alarm level_ = Alarm::Quiet;
  bool unanswered_ = false;   // the autopilot had the car, and no person has taken it since
  bool nobody_took_ = false;  // QNX itself said so, so it will also say who answers
  bool by_itself_ = false;    // the car asked for the driver by itself, and no person has pressed since
  bool known_ = false;        // who had the car is known since this box was switched on
  bool silent_ = false;       // QNX says nothing, since:
  uint32_t silent_since_ = 0;
  bool took_ = false;         // a person asked for the car, last at:
  uint32_t took_ms_ = 0;
  uint8_t car_flags_ = 0;
  uint32_t car_ms_ = 0;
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
