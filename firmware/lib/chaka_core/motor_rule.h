// motor_rule.h: when the wheels of the car may turn, and how fast each side. Pure logic (no Arduino), tested on the host.
// The pins and the PWM are in src/test_bench/motors.cpp, which only obeys. Who drives is decided in QNX, not here.
#pragma once

#include <stdint.h>

#include "car_inputs.h"
#include "demo_frames.h"
#include "takeover_frames.h"

namespace chaka {

constexpr uint32_t kMotorDecisionMs = 600;  // decision every 200 ms: two lost in a row and the AUTO is no longer one
constexpr uint32_t kWheelTestMs = 3000;     // a wheel test ends by itself after this
constexpr uint32_t kSlowDownMs = 1500;      // from any speed to standing still, in a straight line. Adjust it on the floor
// The car's own limit for a warning: TAKEOVER_WARN_MS and TAKEOVER_TELL_MS of the guard, and half a second for its DRIVER
// to arrive. So it only counts when QNX goes on saying TAKEOVER; the test of the guard checks the numbers together.
constexpr uint32_t kWarningMaxMs = 11000;
constexpr uint32_t kLoopLostMs = 200;       // with no order for this long, the timer of motors.cpp stops the wheels
constexpr uint16_t kObstacleMm = 300;       // TAKEOVER_STOP_MM of the guard in QNX; its test checks that they are equal
constexpr uint16_t kAgreeMm = 150;          // TAKEOVER_AGREE_MM: two readings that differ by no more than this agree
constexpr uint8_t kSpeedStartPct = 40;      // of the PWM. Bench guesses, to be adjusted with the car on the floor
constexpr uint8_t kSpeedMaxPct = 80;

uint8_t limit_speed(int pct);  // into 0..kSpeedMaxPct, wherever the number came from

// What each side turns at, forward, in % of the PWM. The two wheels of a side share one channel of the driver.
struct Speeds {
  uint8_t left = 0, right = 0;
  bool any() const { return left != 0 || right != 0; }
};

// The sides of a wheel test. The values are bits: Both is Left and Right.
enum class Wheels : uint8_t { None = 0, Left = 1, Right = 2, Both = 3 };

enum class MotorState : uint8_t {
  NoFreshDecision = 0,  // nothing heard from QNX, or not lately: guard, box, Wi-Fi or bus gone
  NotAuto = 1,          // QNX says STOP or DRIVER
  WaitsForDriver = 2,   // QNX says AUTO, but nobody handed the car over since the board started
  Silenced = 3,         // the BOOT button silenced the whole car
  WheelTest = 4,
  Running = 5,
  SlowingDown = 6,      // on the way to one of the others
  Obstacle = 7,         // the sensors of the car saw it, whatever QNX says
  ByHand = 8,           // a person drives from the phone: ManualDrive says so, never this rule
  OneSensorCap = 9,     // by hand, one press with one sensor alone ran out of time: ManualDrive says so too
};

const char* motor_state_name(MotorState s);

// The wheels turn only while all of this holds: the last decision heard is AUTO or TAKEOVER, it is fresh, the car is not
// silenced, its own sensors answer and see nothing in the way, and the driver handed the car over since the board started.
// So a reset always stops the car, and it stays stopped until a person presses the button: without that, the next AUTO
// would move it again by itself.
//
// After an obstacle, a decision counts only if QNX took it knowing of that obstacle, however long the decision was on its
// way. The car says kObstacleCut in every CarStatus until a decision comes back with the counter of one of those.
//
// When that ends, the car slows down to a stop in kSlowDownMs, watching its own sensors. STOP, or an obstacle that those
// sensors see, cuts at once, also in the middle of slowing down.
//
// It is the same when the decisions stop arriving after the first one, even if QNX noticed nothing and goes on saying
// AUTO: the hand-over is forgotten, and no AUTO counts until QNX said DRIVER, which the car asks for (decisions_lost).
//
// And a warning that goes on for longer than kWarningMaxMs ends the same way, whatever QNX says: only a press starts
// another one.
//
// The hand-over needs both sensors to start: with one of them silent while the wheels stand still, it is forgotten, before
// the first AUTO and after a STOP alike. So AUTO never starts with one sensor. Once it drives, a sensor that fails is a
// warning of QNX, TAKEOVER, as before: the autopilot goes on while the person is told, but once it stops it stays stopped.
//
// The one exception is the wheel test: one side at a time with the wheels in the air, for kWheelTestMs. It exists
// only until the first decision heard from QNX; from then on, and until the next reset, only the rule above counts.
class MotorRule {
 public:
  void set_speed(int left_pct, int right_pct);                // of the autopilot, limited here
  Speeds speed() const { return speed_; }

  void decision(const TakeoverDecision& d, uint32_t now_ms);  // each one that arrives on the bus
  void driver(DriverRequest r);                               // each press: Take counts at once, without asking QNX
  void silence(bool silenced);
  // Each reading of the car's own sensors. True when the road has just closed: an obstacle, or no sensor left. QNX has
  // to hear that now, not in the next period.
  bool sees(const Distance& laser, const Distance& ultrasonic);
  const Distance& laser() const { return laser_; }  // what sees() got last
  const Distance& ultrasonic() const { return ultrasonic_; }
  bool both_answer() const { return laser_.valid && ultrasonic_.valid; }
  // For each CarStatus that leaves, with its counter. True: it has to say kObstacleCut.
  bool tells_obstacle(uint8_t car_counter);

  bool start_test(Wheels w, uint32_t now_ms);  // false if it is not allowed
  void stop_test() { test_ = Wheels::None; }

  Speeds update(uint32_t now_ms);  // call it all the time: what each side turns at right now
  MotorState state() const { return state_; }
  // By the last update(): still true when the decision that stops the wheels came in the same loop.
  bool moving() const { return state_ == MotorState::Running || state_ == MotorState::SlowingDown; }
  bool decisions_lost() const { return lost_; }  // QNX has to hear it: see DriverRequests in car_inputs.h

  // For ManualDrive, which decides what the wheels do when a person drives.
  bool has_the_car() const { return handed_over_ && last_ != Takeover::Driver; }  // also stopped by an obstacle
  bool waits_for_a_person() const { return handed_over_ || unanswered_; }
  bool heard_qnx() const { return heard_; }
  bool sees_obstacle() const { return near_; }
  bool silenced() const { return silenced_; }
  void yield() { stop_test(), cut(); }  // forget the gentle stop: somebody else has the wheels

  // The hazard lights: while the car slows down, and from the moment something took the car from the autopilot, or is
  // about to, until a person presses the button.
  bool hazard() const { return state_ == MotorState::SlowingDown || unanswered_; }

 private:
  void notice_loss(uint32_t now_ms);
  void cut() { turning_ = Speeds{}, slowing_ = false; }

  Speeds speed_{kSpeedStartPct, kSpeedStartPct};
  Speeds turning_;           // what the wheels turned at when they last had permission; zero once they stopped
  bool slowing_ = false;
  uint32_t slow_since_ = 0;
  uint32_t updated_ms_ = 0;  // the last order the motors got

  Freshness fresh_{kMotorDecisionMs};
  bool heard_ = false;       // any decision since the board started
  Takeover last_ = Takeover::Driver;
  bool allowed_ = false;     // by the last decision
  bool handed_over_ = false;
  bool lost_ = false;        // since the decisions stopped arriving, until QNX says DRIVER
  bool silenced_ = false;
  bool near_ = false;        // the sensors of the car see an obstacle
  bool blind_ = true;        // none of them answers, or nobody asked them yet
  Distance laser_, ultrasonic_;
  bool met_obstacle_ = false;  // since the last AUTO: no TAKEOVER moves the car after that
  bool warned_ = false;        // since the last press, for the first time at warned_since_
  uint32_t warned_since_ = 0;
  bool untold_ = false;        // and QNX may not know: the decisions that arrive may be from before it
  bool telling_ = false;       // the CarStatus frames from first_told_ to last_told_ said so
  uint8_t first_told_ = 0, last_told_ = 0;
  bool drove_ = false;       // the autopilot had the car since the last press
  bool unanswered_ = false;
  uint8_t counter_ = 0;      // of the newest decision, and the CarStatus it had heard
  uint8_t heard_car_ = 0;
  Wheels test_ = Wheels::None;
  uint32_t test_since_ = 0;
  MotorState state_ = MotorState::NoFreshDecision;
};

}  // namespace chaka
