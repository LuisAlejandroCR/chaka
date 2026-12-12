// car_inputs.cpp: conversions of the test bench inputs (see car_inputs.h).
#include "car_inputs.h"

namespace chaka {
namespace {

constexpr uint32_t kKnobFullMv = 3100;  // the ESP32-S3 ADC saturates a little below 3.3 V

uint32_t scale(uint32_t millivolts, uint32_t full) {
  return (millivolts >= kKnobFullMv ? kKnobFullMv : millivolts) * full / kKnobFullMv;
}

Distance seen(uint32_t mm) {
  Distance d;
  d.mm = static_cast<uint16_t>(mm < kFarMm ? mm : kFarMm);
  d.valid = true;
  return d;
}

}  // namespace

uint16_t knob_distance_mm(uint32_t millivolts) { return static_cast<uint16_t>(scale(millivolts, 1500)); }
uint8_t knob_confidence_pct(uint32_t millivolts) { return static_cast<uint8_t>(scale(millivolts, 100)); }

Distance laser_distance(uint16_t raw_mm) { return seen(raw_mm); }

Distance ultrasonic_distance(bool started, bool ended, uint32_t pulse_us) {
  if (!started) return Distance{};
  if (!ended || pulse_us > 12000) return seen(kFarMm);
  return seen(pulse_us * 343 / 2000);  // 343 m/s, there and back
}

DriverRequest next_request(DriverRequest last, bool guard_says_driver_has_control) {
  if (last == DriverRequest::None && guard_says_driver_has_control) return DriverRequest::GiveBack;
  return last == DriverRequest::Take ? DriverRequest::GiveBack : DriverRequest::Take;
}

bool PressDetector::pressed(bool down, uint32_t now_ms) {
  if (down != last_) {
    last_ = down;
    since_ = now_ms;
  }
  if (last_ == settled_ || now_ms - since_ < kButtonHoldMs) return false;
  settled_ = last_;
  return settled_;
}

}  // namespace chaka
