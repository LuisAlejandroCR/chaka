// motor_rule.cpp: the safety rule of the motors, the gentle stop and the limited wheel test (see motor_rule.h).
#include "motor_rule.h"

namespace chaka {

// Of two counters that go up by one and wrap around.
static bool later(uint8_t a, uint8_t b) { return static_cast<int8_t>(a - b) > 0; }

uint8_t limit_speed(int pct) {
  if (pct < 0) return 0;
  return pct > kSpeedMaxPct ? kSpeedMaxPct : static_cast<uint8_t>(pct);
}

const char* motor_state_name(MotorState s) {
  switch (s) {
    case MotorState::NoFreshDecision: return "stopped, no fresh decision";
    case MotorState::NotAuto: return "stopped, QNX does not say AUTO";
    case MotorState::WaitsForDriver: return "stopped, press the driver button to hand the car over";
    case MotorState::Silenced: return "stopped, car silent";
    case MotorState::WheelTest: return "wheel test";
    case MotorState::Running: return "running";
    case MotorState::SlowingDown: return "slowing down";
    case MotorState::Obstacle: return "stopped, obstacle ahead";
    case MotorState::ByHand: return "driven by hand";
    case MotorState::OneSensorCap: return "stopped, one sensor alone: release the throttle, then press again";
  }
  return "?";
}

void MotorRule::set_speed(int left_pct, int right_pct) { speed_ = {limit_speed(left_pct), limit_speed(right_pct)}; }

void MotorRule::notice_loss(uint32_t now_ms) {
  if (!heard_ || fresh_.alive(now_ms)) return;
  allowed_ = handed_over_ = false;  // for good: an old AUTO never comes back when the clock wraps around
  lost_ = true;
}

void MotorRule::decision(const TakeoverDecision& d, uint32_t now_ms) {
  notice_loss(now_ms);  // this one may be the first after a silence that update() did not see
  const bool newer = !heard_ || later(d.counter, counter_);
  // QNX started again and counts from zero: it says DRIVER, and it heard the car later than any decision before. It waits
  // for a person, and so does the car: an AUTO of the guard before could still arrive.
  const bool restarted = !newer && d.decision == Takeover::Driver && (lost_ || later(d.heard, heard_car_));
  if (restarted) handed_over_ = false;
  if (d.decision == Takeover::Driver) lost_ = false;
  const uint8_t since_told = d.heard - first_told_, told = last_told_ - first_told_;  // the counter wraps around
  if (telling_ && since_told <= told) untold_ = telling_ = false;
  // A repeated counter is a stuck sender, and an older one a frame that arrived late: they may still stop the car, but
  // they do not move it. And after a loss an AUTO only says that QNX does not know yet.
  heard_ = true;
  stop_test();
  const bool moves = d.decision == Takeover::Auto || d.decision == Takeover::TakeOver;
  if (moves && (!newer || lost_)) return;
  if (newer || restarted) counter_ = d.counter, heard_car_ = d.heard;  // a late STOP does not make a late AUTO new
  last_ = d.decision;
  fresh_.seen(now_ms);
  if (d.decision == Takeover::Stop) cut();
  if (d.decision == Takeover::TakeOver && !warned_) warned_ = true, warned_since_ = now_ms;
  if (!untold_ && (d.decision == Takeover::Auto || d.decision == Takeover::Driver)) met_obstacle_ = near_;
  allowed_ = moves && !met_obstacle_;
  if (d.decision == Takeover::Auto && handed_over_) drove_ = true;
}

void MotorRule::driver(DriverRequest r) {
  stop_test();
  handed_over_ = r == DriverRequest::GiveBack;  // with one sensor silent, update() forgets it: never AUTO with one sensor
  if (!handed_over_) allowed_ = false;  // moving again takes a new AUTO, not the one from before the press
  drove_ = unanswered_ = warned_ = ran_ = false;
}

void MotorRule::silence(bool silenced) {
  stop_test();
  silenced_ = silenced;
  allowed_ = false;
}

bool MotorRule::sees(const Distance& laser, const Distance& ultrasonic) {
  const bool open = !near_ && !blind_, was_near = near_;
  laser_ = laser, ultrasonic_ = ultrasonic;
  blind_ = !laser.valid && !ultrasonic.valid;
  near_ = (laser.valid && laser.mm < kObstacleMm) || (ultrasonic.valid && ultrasonic.mm < kObstacleMm);
  if (near_) {
    cut();
    allowed_ = false;  // once it is gone, moving again takes an AUTO from after QNX heard of it
    met_obstacle_ = true;
    if (!was_near) untold_ = true, telling_ = false;  // a new one: what QNX knows is about the one before
  }
  return open && (near_ || blind_);
}

bool MotorRule::tells_obstacle(uint8_t car_counter) {
  if (!untold_) return false;
  if (!telling_) telling_ = true, first_told_ = car_counter;
  last_told_ = car_counter;
  return true;
}

bool MotorRule::start_test(Wheels w, uint32_t now_ms) {
  if (heard_ || silenced_) return false;
  test_ = w;
  test_since_ = now_ms;
  return true;
}

Speeds MotorRule::update(uint32_t now_ms) {
  // loop() was held up, and the timer already stopped the wheels: they do not start again only to slow down.
  if (now_ms - updated_ms_ > kLoopLostMs) cut();
  updated_ms_ = now_ms;
  if (now_ms - test_since_ >= kWheelTestMs) stop_test();
  notice_loss(now_ms);
  // Nobody watches the road. As with the decisions, sensors that come back do not move the car again: a person does.
  if (blind_) allowed_ = handed_over_ = false;
  if (!ran_ && !both_answer()) handed_over_ = false;  // gone silent between the press and the first AUTO
  if (warned_ && now_ms - warned_since_ >= kWarningMaxMs) allowed_ = handed_over_ = false;
  const bool fresh = fresh_.alive(now_ms);
  if (drove_ && (!fresh || blind_ || last_ == Takeover::Driver || last_ == Takeover::TakeOver)) unanswered_ = true;

  if (fresh && allowed_ && handed_over_ && !silenced_) {
    turning_ = speed_;
    slowing_ = false;
    ran_ = true;
    state_ = MotorState::Running;
    return speed_;
  }
  if (turning_.any()) {
    if (!slowing_) {
      slowing_ = true;
      slow_since_ = now_ms;
    }
    const uint32_t gone_ms = now_ms - slow_since_;
    if (gone_ms < kSlowDownMs) {
      const uint32_t left_ms = kSlowDownMs - gone_ms;  // rounded up: zero means that the stop is over
      const auto slower = [&](uint8_t pct) { return static_cast<uint8_t>((pct * left_ms + kSlowDownMs - 1) / kSlowDownMs); };
      state_ = MotorState::SlowingDown;
      return {slower(turning_.left), slower(turning_.right)};
    }
    cut();
  }

  const bool qnx_lets_it = last_ == Takeover::Auto || last_ == Takeover::TakeOver;
  if (silenced_) state_ = MotorState::Silenced;
  else if (test_ != Wheels::None) state_ = MotorState::WheelTest;
  else if (!fresh) state_ = MotorState::NoFreshDecision;
  else if (qnx_lets_it && met_obstacle_) state_ = MotorState::Obstacle;
  else if (!allowed_) state_ = MotorState::NotAuto;
  else state_ = MotorState::WaitsForDriver;

  const uint8_t tested = static_cast<uint8_t>(test_);
  Speeds out;
  if (tested & static_cast<uint8_t>(Wheels::Left)) out.left = speed_.left;
  if (tested & static_cast<uint8_t>(Wheels::Right)) out.right = speed_.right;
  return out;
}

}  // namespace chaka
