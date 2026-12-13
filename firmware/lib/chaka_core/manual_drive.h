// manual_drive.h: driving by hand from a phone: throttle, brake, steering wheel, gear lever and three speeds. Pure logic
// (no Arduino), tested on the host. It stands next to MotorRule, which is the same for the autopilot; the messages of the
// phone are in remote_link.h, and the Wi-Fi in src/test_bench/remote.cpp.
#pragma once

#include <stdint.h>

#include "motor_rule.h"
#include "takeover_frames.h"

namespace chaka {

constexpr uint32_t kRemoteLostMs = 300;    // the phone sends every 50 ms; with nothing for this long it is lost
constexpr uint32_t kStandStillMs = 300;    // after the power is cut the car still rolls: nothing on board measures it
constexpr uint8_t kLevels = 3;             // the speeds of the paddles, in % of the PWM with the throttle to the floor
constexpr uint8_t kLevelMaxPct[kLevels] = {kSpeedStartPct, 60, kSpeedMaxPct};
constexpr int kInnerAtFullLockPct = 0;     // the side the car turns to, with the wheel to the end. Below 0 it would spin

enum class Gear : uint8_t { P = 0, R = 1, N = 2, D = 3 };
char gear_letter(Gear g);

// What one message of the phone says.
struct Controls {
  uint8_t throttle = 0;   // 0 to 100
  int8_t steering = 0;    // -100, all to the left, to 100
  bool brake = false;
  bool touched = false;   // a finger rests on the wheel, the throttle or the brake, even if it asks for nothing yet
  uint8_t level = 1;      // 1 to kLevels
  uint8_t cuts_seen = 0;  // the last ManualDrive::cuts() this phone heard of
};

// What each side turns at, in % of the PWM; negative is backwards. At zero, the wheels are held or they roll freely.
struct Turning {
  int8_t left = 0, right = 0;
  bool held = true;
  bool any() const { return left != 0 || right != 0; }
};

//   1  Power on, or no phone          gear P: the wheels are held and the throttle does nothing
//   2  Throttle, in D or R            the car moves, with QNX in DRIVER or with no QNX at all; the wheel shares the power
//   3  Throttle released              it slows down gently, as the autopilot does
//   4  Brake                          it stops at once, whoever was driving
//   5  A hand on wheel, throttle or brake while the autopilot has the car: the person takes it (takes_the_car)
//   6  No message for kRemoteLostMs   it stops at once, in P
//   7  Obstacle, in D                 it stops at once, and only R moves. Once it is gone, the throttle has to be released,
//                                     in a message sent after the cut: an older one that arrives late moves nothing forward
//   8  The button of the phone        not here: it is the button of the car (press_driver_button in test_bench)
// The gear changes only with the car standing still and the brake held. While the autopilot has the car, it is D.
// Nothing here can give the car to the autopilot.
class ManualDrive {
 public:
  void controls(const Controls& c, uint32_t now_ms);  // each message of the phone that drives
  void lost();                                        // it said goodbye, or somebody else drives now
  bool shift(Gear wanted, uint32_t now_ms);           // false if it is refused; it is not kept for later

  // Row 5. True until the car and QNX know: the caller asks for DRIVER, as with a press. It is also the answer to a
  // warning that ran out, and to a car that stopped by itself.
  bool takes_the_car(const MotorRule& autopilot, const TakeoverDecision& last_heard, uint32_t now_ms) const;

  // Call it all the time, instead of autopilot.update(): what the wheels do right now, whoever drives.
  Turning update(MotorRule& autopilot, uint32_t now_ms);

  Gear gear() const { return gear_; }
  MotorState state() const { return state_; }      // of the wheels, whoever drives
  bool moving() const { return moving_; }          // the wheels have power
  bool by_hand() const { return power_ != 0; }     // and it is the person who gives it
  uint8_t cuts() const { return cuts_; }           // obstacles so far: the phone sends back the last one it knows
  bool blocked() const { return state_ == MotorState::Obstacle && !autopilot_has_it_; }  // row 7: only R gets out

 private:
  bool here(uint32_t now_ms) const { return heard_ && now_ms - heard_ms_ < kRemoteLostMs; }
  bool hand_on() const { return c_.touched || c_.brake || c_.throttle != 0 || c_.steering != 0; }
  Turning by_wheel() const;

  Controls c_;
  bool heard_ = false;          // a phone drives, and since its last message
  uint32_t heard_ms_ = 0;
  Gear gear_ = Gear::P;
  int32_t power_ = 0;           // in thousandths of 1 %, towards the gear
  uint32_t updated_ms_ = 0;
  bool moving_ = false;
  bool rolls_ = false;          // the power was cut at stopped_ms_, less than kStandStillMs ago
  uint32_t stopped_ms_ = 0;
  bool release_first_ = false;  // since an obstacle, until a phone that knows of it has the throttle released
  bool near_ = false;
  uint8_t cuts_ = 0;
  bool autopilot_has_it_ = false;
  MotorState state_ = MotorState::NoFreshDecision;
};

}  // namespace chaka
