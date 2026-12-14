// manual_drive.cpp: the rule of driving by hand (see manual_drive.h).
#include "manual_drive.h"

namespace chaka {
namespace {

constexpr int32_t kPerPct = 1000;
constexpr int32_t kReleasePerMs = kSpeedMaxPct * kPerPct / static_cast<int32_t>(kSlowDownMs);

int32_t clamp(int32_t v, int32_t low, int32_t high) { return v < low ? low : v > high ? high : v; }

// A brake that stays pressed by itself (HOLD) and a wheel left turned are not a hand: with them the button of the car can still
// give it to the autopilot. Every finger says "touched".
bool hand_on(const Controls& c) { return c.touched || c.throttle != 0; }

}  // namespace

char gear_letter(Gear g) { return "PRND"[static_cast<uint8_t>(g) & 3]; }

void ManualDrive::controls(const Controls& c, uint32_t heard_ms) {
  late(c);
  c_ = c;
  if (c.level <= 1) from_one_ = false;
  if (c.throttle == 0 && static_cast<int32_t>(heard_ms - kept_ms_) >= 0) let_go_first_ = false;
  heard_ = true;
  heard_ms_ = heard_ms;
}

void ManualDrive::late(const Controls& c) {
  // While the finger that was alone on the brake at the press is waited for, a message with only that finger is no hand.
  const bool that_finger = giving_ && foot_ && c.foot && c.throttle == 0;
  hand_ = hand_ || (hand_on(c) && !that_finger);
  braked_ = braked_ || c.brake;
}

void ManualDrive::lost() {
  c_ = Controls{};
  heard_ = false;
  power_ = 0;
  gear_ = Gear::P;  // while the autopilot has the car, the next update says D again
}

bool ManualDrive::shift(Gear wanted, uint32_t now_ms) {
  if (wanted == gear_) return true;
  if (!here(now_ms) || autopilot_has_it_ || !c_.brake || c_.throttle != 0 || moving_ || rolls_) return false;
  gear_ = wanted;
  return true;
}

bool ManualDrive::hand() const { return hand_on(c_); }

bool ManualDrive::start_giving(const MotorRule& autopilot, uint32_t now_ms) {
  if (!braked(now_ms) || c_.throttle != 0 || (c_.touched && !c_.foot) || !still() || autopilot_has_it_ || autopilot.sees_obstacle() ||
      autopilot.silenced())
    return false;
  gear_ = Gear::D;
  giving_ = true;
  giving_since_ = now_ms;
  foot_ = c_.foot;
  hand_ = false;  // what came before the press is not a hand that regrets it
  return true;
}

bool ManualDrive::goes_on_giving(const MotorRule& autopilot, bool fine, uint32_t now_ms) {
  if (foot_ && c_.foot) giving_since_ = now_ms;  // the finger is still there, alone: the half second starts again when it leaves
  else foot_ = false;
  if (fine && braked(now_ms) && c_.throttle == 0 && gear_ == Gear::D && !hand_ && (foot_ || !c_.touched) && !autopilot.sees_obstacle() &&
      !autopilot.silenced())
    return true;
  stop_giving(now_ms);
  return false;
}

void ManualDrive::stop_giving(uint32_t now_ms) {
  giving_ = false;
  let_go_first_ = true;
  kept_ms_ = now_ms;
}

uint8_t ManualDrive::level() const {
  return gear_ != Gear::D || from_one_ ? 1 : static_cast<uint8_t>(clamp(c_.level, 1, kLevels));
}

bool ManualDrive::takes_the_car(const MotorRule& autopilot, const TakeoverDecision& last_heard, uint32_t now_ms) const {
  if (!hand_ && !(here(now_ms) && hand_on(c_))) return false;
  const bool qnx_waits = autopilot.heard_qnx() && (last_heard.decision != Takeover::Driver ||
                                                  last_heard.reason == TakeoverReason::NobodyTook);
  return autopilot.waits_for_a_person() || qnx_waits;
}

// The side the car turns to gets less; the other one, what the throttle says. So no side ever goes over it.
Turning ManualDrive::by_wheel() const {
  const int32_t steering = clamp(c_.steering, -100, 100);
  const int32_t turn = steering < 0 ? -steering : steering;
  const int32_t inner = power_ / 100 * (100 - turn * (100 - kInnerAtFullLockPct) / 100);
  const auto pct = [&](int32_t power) {
    const int32_t up = power >= 0 ? (power + kPerPct - 1) / kPerPct : power / kPerPct;
    return static_cast<int8_t>(clamp(gear_ == Gear::R ? -up : up, -kSpeedMaxPct, kSpeedMaxPct));
  };
  Turning t;
  t.left = pct(steering < 0 ? inner : power_);
  t.right = pct(steering > 0 ? inner : power_);
  return t;
}

Turning ManualDrive::update(MotorRule& autopilot, uint32_t now_ms) {
  const Speeds own = autopilot.update(now_ms);
  const uint32_t passed_ms = now_ms - updated_ms_;
  updated_ms_ = now_ms;
  // loop() was held up, and the timer stopped the wheels: they do not start again from the power they had.
  if (passed_ms > kLoopLostMs) power_ = 0;
  if (heard_ && !here(now_ms)) lost(), lost_ms_ = now_ms;
  const bool brake = c_.brake || braked_;
  hand_ = braked_ = false;
  autopilot_has_it_ = autopilot.has_the_car();
  if (autopilot_has_it_) gear_ = Gear::D;
  else if (!heard_) gear_ = Gear::P;
  if (gear_ == Gear::D && was_in_ != Gear::D) from_one_ = true;
  was_in_ = gear_;
  state_ = autopilot.state();

  if (autopilot.sees_obstacle() && !near_) ++cuts_;
  near_ = autopilot.sees_obstacle();
  if (near_) release_first_ = true;
  else if (heard_ && c_.throttle == 0 && c_.cuts_seen == cuts_) release_first_ = false;
  const bool closed = gear_ == Gear::D && !autopilot_has_it_ && release_first_;
  const bool pressed =
      c_.throttle != 0 && !giving_ && !let_go_first_ && (gear_ == Gear::D || gear_ == Gear::R) && !autopilot_has_it_ && !autopilot.silenced();

  Turning out;
  if (brake || (autopilot.silenced() && !own.any())) {
    autopilot.yield();
    autopilot.update(now_ms);  // what it says of itself after the cut
    state_ = autopilot.state();
    power_ = 0;
  } else if (closed) {
    autopilot.yield();
    power_ = 0;
    state_ = MotorState::Obstacle;
  } else if (autopilot_has_it_ || (own.any() && !pressed)) {  // the autopilot, or its own gentle stop
    power_ = 0;
    out.left = static_cast<int8_t>(own.left), out.right = static_cast<int8_t>(own.right);
  } else {
    if (own.any()) {  // the throttle goes on from the speed the car has
      power_ = (own.left > own.right ? own.left : own.right) * kPerPct;
      autopilot.yield();
    }
    const int32_t asked = pressed ? clamp(c_.throttle, 0, 100) * kLevelMaxPct[level() - 1] * (kPerPct / 100) : 0;
    const int32_t slower = passed_ms < kSlowDownMs ? power_ - static_cast<int32_t>(passed_ms) * kReleasePerMs : 0;
    power_ = slower > asked ? slower : asked;
    out = by_wheel();
    if (power_ != 0) state_ = MotorState::ByHand;
  }

  if (moving_ && !out.any()) rolls_ = true, stopped_ms_ = now_ms;
  if (rolls_ && now_ms - stopped_ms_ >= kStandStillMs) rolls_ = false;
  moving_ = out.any();
  out.held = gear_ != Gear::N || brake || autopilot.silenced();
  return out;
}

}  // namespace chaka
