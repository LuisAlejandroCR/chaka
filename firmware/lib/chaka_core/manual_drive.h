// manual_drive.h: driving by hand from a phone: throttle, brake, steering wheel, gear lever and three speeds. Pure logic
// (no Arduino), tested on the host. It stands next to MotorRule, which is the same for the autopilot; the messages of the
// phone are in remote_link.h, and the Wi-Fi in src/test_bench/remote.cpp.
#pragma once

#include <stdint.h>

#include "motor_rule.h"
#include "takeover_frames.h"

namespace chaka {

// An order of the phone counts for this long, from the moment the car said the last thing that phone had heard when it sent
// it: so the car measures its age with its own clock. In it fit the 100 ms between two words of the car and
// some 250 of delay, on the air and in the phone. With no newer order, the phone is lost.
constexpr uint32_t kRemoteLostMs = 400;
constexpr uint32_t kStandStillMs = 300;    // after the power is cut the car still rolls: nothing on board measures it
// How long everybody sees the lever in D before the autopilot gets the car. It is longer than kRemoteLostMs, so a phone that
// went away as it pressed is missed before that.
constexpr uint32_t kShowDriveMs = 500;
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
  bool foot = false;      // and the only finger down is the one on the brake: that one is waited for while the car is given
  uint8_t level = 1;      // 1 to kLevels. The one that counts is ManualDrive::level()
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
//   6  No order for kRemoteLostMs     it stops at once, in P. What was sent before that counts for nothing when it arrives
//   7  Obstacle, in D                 it stops at once, and only R moves. Once it is gone, the throttle has to be released,
//                                     in a message sent after the cut: an older one that arrives late moves nothing forward
//   8  The button of the phone        not here: it is the button of the car (press_driver_button in test_bench). But with a
//                                     phone at the controls, either button gives the car only with the brake on, by HOLD or by
//                                     a finger, until QNX says AUTO: releasing the throttle does not stop a car, and nothing on
//                                     board measures that its wheels stopped. And with the lever in P, R or N, or a finger
//                                     still on the brake, it is given in two steps: the lever goes to D, and kShowDriveMs
//                                     after that, or after the finger left, QNX is asked (start_giving, goes_on_giving).
//                                     Only that finger, alone on the brake, is waited for: any other one is a hand that
//                                     keeps the car, also at the press
//   9  The paddles                    only in D: R always goes at speed 1, and each time that the lever gets to D it starts
//                                     at 1 too, whatever the phone says, until the phone says 1 and then another one
// The gear changes only with the car standing still, the brake held and the throttle released: HOLD keeps the brake by itself,
// so a thumb can rest on the throttle in P, and the new gear would set the car off. While the autopilot has the car, it is D.
// The button of row 8 is the other way to D, and it needs the brake too.
// Nothing here can give the car to the autopilot. And what moves, gives or shifts needs a fresh order, while what stops
// does not: a brake, or a hand that takes the car, counts however late it arrives.
class ManualDrive {
 public:
  // heard_ms: when the car said the last thing that the phone had heard. Whoever calls asks this first, for every order:
  // fresh, and from after the last time the phone was lost.
  bool counts(uint32_t heard_ms, uint32_t now_ms) const {
    const uint32_t age_ms = now_ms - heard_ms;
    return age_ms < kRemoteLostMs && age_ms < now_ms - lost_ms_;
  }
  void controls(const Controls& c, uint32_t heard_ms);  // each message of the phone that drives, if it counts
  void late(const Controls& c);                         // and if it does not: only its brake and its hand
  void lost();                                          // it said goodbye, or somebody else drives now
  bool shift(Gear wanted, uint32_t now_ms);             // false if it is refused; it is not kept for later
  bool here(uint32_t now_ms) const { return heard_ && age_ms(now_ms) < kRemoteLostMs; }  // the phone that drives
  uint32_t age_ms(uint32_t now_ms) const { return heard_ ? now_ms - heard_ms_ : 0; }     // of its last order

  // Row 5. True until the car and QNX know: the caller asks for DRIVER, as with a press. It is also the answer to a
  // warning that ran out, and to a car that stopped by itself.
  bool takes_the_car(const MotorRule& autopilot, const TakeoverDecision& last_heard, uint32_t now_ms) const;

  bool braked(uint32_t now_ms) const { return here(now_ms) && c_.brake; }  // by the phone that drives: HOLD or a finger
  bool hand() const;                                                       // a finger is on a control, in its last message

  // Row 8. False, and nothing changes, if the car does not stand still with the brake on, a finger is on anything but the
  // brake, or it sees something in the way.
  bool start_giving(const MotorRule& autopilot, uint32_t now_ms);
  // Ask it in each loop after the messages of the phone, while giving(). False: the car stays with the person, in D, because of
  // an obstacle, a brake let go, a hand (but the finger that was alone on the brake at the press is waited for, until it leaves),
  // a phone that is gone or something wrong (fine is what QNX and the caller know). And the throttle that ended it moves
  // nothing until it is released by a phone that knows.
  bool goes_on_giving(const MotorRule& autopilot, bool fine, uint32_t now_ms);
  bool shown(uint32_t now_ms) const { return giving_ && now_ms - giving_since_ >= kShowDriveMs; }  // now QNX may be asked
  void stop_giving(uint32_t now_ms);
  bool giving() const { return giving_; }

  // Call it all the time, instead of autopilot.update(): what the wheels do right now, whoever drives.
  Turning update(MotorRule& autopilot, uint32_t now_ms);

  Gear gear() const { return gear_; }
  uint8_t level() const;                           // the speed of the paddles that the car uses: row 9
  MotorState state() const { return state_; }      // of the wheels, whoever drives
  bool moving() const { return moving_; }          // the wheels have power
  bool still() const { return !moving_ && !rolls_; }  // for as long as a gear needs: before that, nobody gives the car either
  bool near() const { return near_; }              // something in the way, whatever the gear
  bool by_hand() const { return power_ != 0; }     // and it is the person who gives it
  uint8_t cuts() const { return cuts_; }           // obstacles so far: the phone sends back the last one it knows
  bool blocked() const { return state_ == MotorState::Obstacle && !autopilot_has_it_; }  // row 7: only R gets out

 private:
  Turning by_wheel() const;

  Controls c_;
  bool heard_ = false;          // a phone drives, and from when its last order is
  uint32_t heard_ms_ = 0;
  uint32_t lost_ms_ = 0;        // the last time it went silent
  bool hand_ = false, braked_ = false;  // in any message since the last update(), also if the next one let go
  Gear gear_ = Gear::P;
  Gear was_in_ = Gear::P;       // at the last update()
  bool from_one_ = false;       // since the lever got to D, until the phone says speed 1
  int32_t power_ = 0;           // in thousandths of 1 %, towards the gear
  uint32_t updated_ms_ = 0;
  bool moving_ = false;
  bool rolls_ = false;          // the power was cut at stopped_ms_, less than kStandStillMs ago
  uint32_t stopped_ms_ = 0;
  bool release_first_ = false;  // since an obstacle, until a phone that knows of it has the throttle released
  bool giving_ = false;
  uint32_t giving_since_ = 0;
  bool foot_ = false;           // and the finger that was alone on the brake when it began is still there, alone
  bool let_go_first_ = false;   // since it ended, at kept_ms_, until a phone that knows has the throttle released
  uint32_t kept_ms_ = 0;
  bool near_ = false;
  uint8_t cuts_ = 0;
  bool autopilot_has_it_ = false;
  MotorState state_ = MotorState::NoFreshDecision;
};

}  // namespace chaka
