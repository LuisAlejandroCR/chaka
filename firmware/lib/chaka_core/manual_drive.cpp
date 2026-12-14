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

Alone alone(const Distance& laser, const Distance& ultrasonic) {
  if (!laser.valid && !ultrasonic.valid) return Alone::NoneAnswers;
  if (!laser.valid) return Alone::LaserMissing;
  if (!ultrasonic.valid) return Alone::UltrasonicMissing;
  // As the guard says: 290 and 310 mm agree on an obstacle, and so do 200 and 340. Only a gap wider than kAgreeMm is a doubt.
  const uint16_t near = laser.mm < ultrasonic.mm ? laser.mm : ultrasonic.mm, far = laser.mm < ultrasonic.mm ? ultrasonic.mm : laser.mm;
  return near < kObstacleMm && far >= kObstacleMm && far - near > kAgreeMm ? Alone::OnlyOneSees : Alone::No;
}

const char* alone_name(Alone a) {
  switch (a) {
    case Alone::No: return "both agree";
    case Alone::LaserMissing: return "laser missing";
    case Alone::UltrasonicMissing: return "ultrasonic missing";
    case Alone::NoneAnswers: return "none answers";
    case Alone::OnlyOneSees: return "only one sees it";
  }
  return "?";
}

bool ManualDrive::closed_case(AloneCase& out) {
  if (told_) return false;
  told_ = true;
  out = done_;
  return true;
}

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
      autopilot.silenced() || !autopilot.both_answer())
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
      !autopilot.silenced() && autopilot.both_answer())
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
  return gear_ != Gear::D || from_one_ || slow_ ? 1 : static_cast<uint8_t>(clamp(c_.level, 1, kLevels));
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

  const Alone was = alone_;
  alone_ = chaka::alone(autopilot.laser(), autopilot.ultrasonic());
  if (alone_ != was) {  // the record: one case ends, and maybe another one begins
    if (was != Alone::No && (case_.presses > 0 || now_ms - case_.began_ms >= kAloneCaseMinMs)) {
      case_.ended_ms = now_ms;
      done_ = case_;
      told_ = false;
    }
    case_ = AloneCase{};
    if (alone_ != Alone::No) {
      case_.kind = alone_;
      case_.laser_first = autopilot.laser(), case_.ultrasonic_first = autopilot.ultrasonic();
      case_.began_ms = now_ms;
      case_.presses = one_press_ ? 1 : 0;
    }
  }
  if (alone_ != Alone::No) case_.laser_last = autopilot.laser(), case_.ultrasonic_last = autopilot.ultrasonic();

  const bool sees = autopilot.sees_obstacle();
  // Row 11: both see it now, or only the one that answers, after only one did: a new cut, and the release before it counts
  // for nothing.
  const bool for_real = sees && alone_ != Alone::OnlyOneSees;
  if (sees && (!near_ || (for_real && was == Alone::OnlyOneSees))) ++cuts_;
  near_ = sees;
  const bool in_d = gear_ == Gear::D && !autopilot_has_it_;
  const bool released = heard_ && c_.throttle == 0 && c_.cuts_seen == cuts_;
  if (near_) release_first_ = true;
  else if (released) release_first_ = false;
  if (in_d && alone_ == Alone::OnlyOneSees) {
    if (refused_ && released) permit_ = true;
  } else {
    if (permit_ && !near_) release_first_ = false;  // the press that goes on came after the release: nothing to repeat
    permit_ = refused_ = false;
  }
  // Rows 10 to 12. Released by the phone that drives: the next press is a new one.
  if (!heard_ || c_.throttle == 0) slow_ = one_press_ = capped_ = false;
  const bool single = in_d && alone_ != Alone::No;
  if (single) slow_ = true;
  const bool closed = in_d && release_first_ && !permit_;
  const bool pressed =
      c_.throttle != 0 && !giving_ && !let_go_first_ && (gear_ == Gear::D || gear_ == Gear::R) && !autopilot_has_it_ && !autopilot.silenced();
  if (closed && pressed && !brake && alone_ == Alone::OnlyOneSees) refused_ = true;  // a braked press is not the one that is cut
  if (pressed && single && !closed) {
    if (!one_press_) one_press_ = true, press_since_ = now_ms, ++case_.presses;
    if (now_ms - press_since_ >= kOneSensorPressMs) capped_ = case_.capped = true;
  }

  Turning out;
  if (brake || (autopilot.silenced() && !own.any())) {
    autopilot.yield();
    autopilot.update(now_ms);  // what it says of itself after the cut
    state_ = autopilot.state();
    power_ = 0;
  } else if (closed || capped_) {
    autopilot.yield();
    power_ = 0;
    state_ = closed ? MotorState::Obstacle : MotorState::OneSensorCap;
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

  if (alone_ != Alone::No && in_d && power_ > 0 && out.any() && passed_ms <= kLoopLostMs) case_.forward_ms += passed_ms;
  if (moving_ && !out.any()) rolls_ = true, stopped_ms_ = now_ms;
  if (rolls_ && now_ms - stopped_ms_ >= kStandStillMs) rolls_ = false;
  moving_ = out.any();
  out.held = gear_ != Gear::N || brake || autopilot.silenced();
  return out;
}

}  // namespace chaka
