// car_inputs.h: how the test bench turns knobs, an echo pulse and a button into the numbers of CarStatus.
// Pure logic (no Arduino), tested on the host. The frames themselves are in takeover_frames.h; the pins in pins.h.
#pragma once

#include <stdint.h>

#include "takeover_frames.h"

namespace chaka {

// "Nothing in range" is a valid reading: far. A sensor that does not answer is a missing one, never a far one.
constexpr uint16_t kFarMm = 2000;

struct Distance {
  uint16_t mm = 0;
  bool valid = false;
};

// A test knob, from the millivolts on its pin (0 to 3.3 V): distance from 0 to 1500 mm, confidence from 0 to 100 %.
uint16_t knob_distance_mm(uint32_t millivolts);
uint8_t knob_confidence_pct(uint32_t millivolts);

// The laser answers with millimetres; 8190 or more is its way of saying "no target".
Distance laser_distance(uint16_t raw_mm);

// The ultrasonic sensor answers with a pulse as long as the sound took to go and come back. No pulse at all means
// nobody is there; a pulse cut off by the wait (ended = false) means there was no echo in range.
Distance ultrasonic_distance(bool started, bool ended, uint32_t pulse_us);

// That pulse, from an interrupt that only says when each edge came. So it lasts what it lasted, however late the task that
// reads it wakes up: each ms of delay in a loop that waits for the edges is 17 cm. start() comes before each trigger.
// The wire runs next to motors: what lasts less than the echo of something at 1 cm is a spike, not an echo.
constexpr uint32_t kEchoMinUs = 60;

class EchoPulse {
 public:
  void start() { edges_ = 0; }
  void edge(uint32_t at_us) {
    if (edges_ > 1) return;
    at_us_[edges_] = at_us;
    edges_ = edges_ == 1 && lasted_us_() < kEchoMinUs ? 0 : edges_ + 1;
  }
  bool started() const { return edges_ > 0; }
  bool ended() const { return edges_ > 1; }
  uint32_t lasted_us() const { return ended() ? lasted_us_() : 0; }

 private:
  uint32_t lasted_us_() const { return at_us_[1] - at_us_[0]; }
  volatile uint32_t at_us_[2] = {0, 0};
  volatile uint8_t edges_ = 0;  // written last: the moment is already there
};

// What is left of a reading taken at at_ms: after this long, a missing sensor. A stuck one must not look alive.
constexpr uint32_t kReadingMaxAgeMs = 300;
Distance still_valid(const Distance& d, uint32_t at_ms, uint32_t now_ms);

// A distance typed on the serial port, for a rehearsal with no sensors and no knobs. It looks like a reading of a real
// sensor: never farther than kFarMm. A negative number is not a distance.
Distance typed_distance(int mm);

// Where the car takes its distances from. The board remembers the first two. Simulated is forgotten at every reset:
// a car must never start with made-up distances.
enum class Source : uint8_t { Knobs = 0, Sensors = 1, Simulated = 2 };

const char* source_name(Source s);  // the word of the serial port: knobs, sensors or sim
bool source_from_name(const char* name, Source& out);
inline bool source_is_remembered(Source s) { return s != Source::Simulated; }

// The flags of CarStatus: which sensors answer, and whether they are real ones.
uint8_t car_flags(const Distance& laser, const Distance& ultrasonic, Source s);

// What CarStatus says the driver asks for. QNX keeps the control with the driver, not the car, so the car never insists:
//   Take is repeated until QNX says DRIVER, and then it is done. The car asks for it by itself when it stops hearing
//   QNX: if QNX still hears the car, nobody else can tell it that its AUTO no longer arrives.
//   GiveBack is repeated for kGiveBackMs, so a lost frame does not lose the press, and then it is over, obeyed or not.
//   A GiveBack that stayed would look like a driver who hands the car over again after every fault.
// QNX takes a moment to obey a GiveBack, and says DRIVER meanwhile. A second press within kUndoMs is a driver who thought
// better of it, so it is a Take, and no Take ends before that time: the DRIVER it hears may be the one from before.
// Only a press that could be obeyed is undone. One made during a fault did nothing, so the next one is a GiveBack again.
constexpr uint32_t kGiveBackMs = 300;
constexpr uint32_t kUndoMs = 1000;

class DriverRequests {
 public:
  // A press asks for the opposite of who has the car now, so one press is always enough; or it undoes a GiveBack.
  // qnx_can_obey: nothing is wrong right now, so a GiveBack made at this moment counts.
  DriverRequest press(bool driver_has_it, bool qnx_can_obey, uint32_t now_ms);
  // A hand on the wheel or the pedals of the phone: always a Take. False if a person was already asking for it.
  bool take(uint32_t now_ms);
  // Whoever gave the car back went away before it started: a Take that no person made.
  void withdraw(uint32_t now_ms);
  // For every frame. decisions_lost comes from MotorRule, and it ends when QNX says DRIVER.
  DriverRequest now(bool qnx_says_driver, bool decisions_lost, uint32_t now_ms);
  bool by_itself() const { return by_itself_; }  // what now() said last is not a press: see kAsksByItself

 private:
  DriverRequest asked_ = DriverRequest::None;
  bool by_itself_ = false;
  bool can_undo_ = false;  // the last press, at since_, gave the car back
  uint32_t since_ = 0;
};

// A push button whose wire runs next to motors: a press counts once it held for 30 ms, so a spike never hands the
// car over. The next press counts only after the button was up for half a second: with a loose contact, one press
// that took the control would give it back to the autopilot by itself.
constexpr uint32_t kButtonHoldMs = 30;
constexpr uint32_t kButtonRestMs = 500;

class PressDetector {
 public:
  bool pressed(bool down, uint32_t now_ms);  // call it all the time: true once per press

 private:
  bool last_ = false;
  bool settled_ = false;
  uint32_t since_ = 0;
};

}  // namespace chaka
