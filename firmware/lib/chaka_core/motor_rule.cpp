// motor_rule.cpp: the safety rule of the motors and the limited wheel test (see motor_rule.h).
#include "motor_rule.h"

namespace chaka {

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
  }
  return "?";
}

void MotorRule::notice_loss(uint32_t now_ms) {
  if (!heard_ || fresh_.alive(now_ms)) return;
  auto_ = handed_over_ = false;  // for good: an old AUTO never comes back when the clock wraps around
  lost_ = true;
}

void MotorRule::decision(const TakeoverDecision& d, uint32_t now_ms) {
  notice_loss(now_ms);  // this one may be the first after a silence that update() did not see
  if (d.decision == Takeover::Driver) lost_ = false;
  const bool repeated = heard_ && d.counter == counter_;
  heard_ = true;
  counter_ = d.counter;
  stop_test();
  // A repeated counter is a stuck sender: it may still stop the car, but it does not keep it moving. And after a loss
  // an AUTO only says that QNX does not know yet.
  const bool is_auto = d.decision == Takeover::Auto;
  if (is_auto && (repeated || lost_)) return;
  auto_ = is_auto;
  fresh_.seen(now_ms);
}

void MotorRule::driver(DriverRequest r) {
  stop_test();
  handed_over_ = r == DriverRequest::GiveBack;
  if (!handed_over_) auto_ = false;  // moving again takes a new AUTO, not the one from before the press
}

void MotorRule::silence(bool silenced) {
  stop_test();
  silenced_ = silenced;
  auto_ = false;
}

bool MotorRule::start_test(Wheels w, uint32_t now_ms) {
  if (heard_ || silenced_) return false;
  test_ = w;
  test_since_ = now_ms;
  return true;
}

Wheels MotorRule::update(uint32_t now_ms) {
  if (now_ms - test_since_ >= kWheelTestMs) stop_test();
  notice_loss(now_ms);
  const bool fresh = fresh_.alive(now_ms);

  if (silenced_) state_ = MotorState::Silenced;
  else if (test_ != Wheels::None) state_ = MotorState::WheelTest;
  else if (!fresh) state_ = MotorState::NoFreshDecision;
  else if (!auto_) state_ = MotorState::NotAuto;
  else if (!handed_over_) state_ = MotorState::WaitsForDriver;
  else state_ = MotorState::Running;

  if (state_ == MotorState::Running) return Wheels::Both;
  return state_ == MotorState::WheelTest ? test_ : Wheels::None;
}

}  // namespace chaka
