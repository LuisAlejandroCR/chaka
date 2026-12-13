// motor_rule.h: when the wheels of the car may turn, and how fast. Pure logic (no Arduino), tested on the host.
// The pins and the PWM are in src/test_bench/motors.cpp, which only obeys. Who drives is decided in QNX, not here.
#pragma once

#include <stdint.h>

#include "demo_frames.h"
#include "takeover_frames.h"

namespace chaka {

constexpr uint32_t kMotorDecisionMs = 600;  // decision every 200 ms: two lost in a row and the AUTO is no longer one
constexpr uint32_t kWheelTestMs = 3000;     // a wheel test ends by itself after this
constexpr uint8_t kSpeedStartPct = 40;      // of the PWM. Bench guesses, to be adjusted with the car on the floor
constexpr uint8_t kSpeedMaxPct = 80;

uint8_t limit_speed(int pct);  // into 0..kSpeedMaxPct, wherever the number came from

// The two wheels of each side share one channel of the driver. The values are bits: Both is Left and Right.
enum class Wheels : uint8_t { None = 0, Left = 1, Right = 2, Both = 3 };

enum class MotorState : uint8_t {
  NoFreshDecision = 0,  // nothing heard from QNX, or not lately: guard, box, Wi-Fi or bus gone
  NotAuto = 1,          // QNX says STOP or DRIVER
  WaitsForDriver = 2,   // QNX says AUTO, but nobody handed the car over since the board started
  Silenced = 3,         // the BOOT button silenced the whole car
  WheelTest = 4,
  Running = 5,
};

const char* motor_state_name(MotorState s);

// The wheels turn only while all of this holds: the last decision heard is AUTO, it is fresh, the car is not
// silenced, and the driver handed the car over since the board started. So a reset always stops the car, and it
// stays stopped until a person presses the button: without that, the next AUTO would move it again by itself.
//
// It is the same when the decisions stop arriving after the first one, even if QNX noticed nothing and goes on saying
// AUTO: the hand-over is forgotten, and no AUTO counts until QNX said DRIVER, which the car asks for (decisions_lost).
//
// The one exception is the wheel test: one side at a time with the wheels in the air, for kWheelTestMs. It exists
// only until the first decision heard from QNX; from then on, and until the next reset, only the rule above counts.
class MotorRule {
 public:
  void decision(const TakeoverDecision& d, uint32_t now_ms);  // each one that arrives on the bus
  void driver(DriverRequest r);                               // each press: Take stops at once, without asking QNX
  void silence(bool silenced);

  bool start_test(Wheels w, uint32_t now_ms);  // false if it is not allowed
  void stop_test() { test_ = Wheels::None; }

  Wheels update(uint32_t now_ms);  // call it all the time: what may turn right now
  MotorState state() const { return state_; }
  bool decisions_lost() const { return lost_; }  // QNX has to hear it: see DriverRequests in car_inputs.h

 private:
  void notice_loss(uint32_t now_ms);

  Freshness fresh_{kMotorDecisionMs};
  bool heard_ = false;  // any decision since the board started
  bool auto_ = false;
  bool handed_over_ = false;
  bool lost_ = false;  // since the decisions stopped arriving, until QNX says DRIVER
  bool silenced_ = false;
  uint8_t counter_ = 0;
  Wheels test_ = Wheels::None;
  uint32_t test_since_ = 0;
  MotorState state_ = MotorState::NoFreshDecision;
};

}  // namespace chaka
