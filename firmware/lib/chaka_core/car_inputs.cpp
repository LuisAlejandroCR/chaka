// car_inputs.cpp: conversions of the test bench inputs (see car_inputs.h).
#include "car_inputs.h"

#include <string.h>

#include <initializer_list>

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

Distance still_valid(const Distance& d, uint32_t at_ms, uint32_t now_ms) {
  // Signed: the sensors are read in a task of their own, which may have stored this one a moment after now_ms was taken.
  const int32_t age = static_cast<int32_t>(now_ms - at_ms);
  return age < static_cast<int32_t>(kReadingMaxAgeMs) ? d : Distance{};
}

Distance typed_distance(int mm) { return mm < 0 ? Distance{} : seen(static_cast<uint32_t>(mm)); }

const char* source_name(Source s) {
  switch (s) {
    case Source::Knobs: return "knobs";
    case Source::Sensors: return "sensors";
    case Source::Simulated: return "sim";
  }
  return "?";
}

bool source_from_name(const char* name, Source& out) {
  for (const Source s : {Source::Knobs, Source::Sensors, Source::Simulated})
    if (strcmp(name, source_name(s)) == 0) {
      out = s;
      return true;
    }
  return false;
}

uint8_t car_flags(const Distance& laser, const Distance& ultrasonic, Source s) {
  return (laser.valid ? kLaserValid : 0) | (ultrasonic.valid ? kUltrasonicValid : 0) |
         (s == Source::Sensors ? kFromSensors : 0);
}

DriverRequest DriverRequests::press(bool driver_has_it, bool qnx_can_obey, uint32_t now_ms) {
  const bool undo = can_undo_ && now_ms - since_ < kUndoMs;
  asked_ = driver_has_it && !undo ? DriverRequest::GiveBack : DriverRequest::Take;
  by_itself_ = false;
  can_undo_ = asked_ == DriverRequest::GiveBack && qnx_can_obey;
  since_ = now_ms;
  return asked_;
}

bool DriverRequests::take(uint32_t now_ms) {
  if (asked_ == DriverRequest::Take && !by_itself_) return false;
  asked_ = DriverRequest::Take;
  by_itself_ = can_undo_ = false;
  since_ = now_ms;
  return true;
}

void DriverRequests::withdraw(uint32_t now_ms) {
  asked_ = DriverRequest::Take;
  by_itself_ = true;
  can_undo_ = false;
  since_ = now_ms;
}

DriverRequest DriverRequests::now(bool qnx_says_driver, bool decisions_lost, uint32_t now_ms) {
  if (decisions_lost && asked_ != DriverRequest::Take) asked_ = DriverRequest::Take, by_itself_ = true;
  const uint32_t asked_ms = now_ms - since_;
  const bool done = asked_ == DriverRequest::Take ? qnx_says_driver && asked_ms >= kUndoMs : asked_ms >= kGiveBackMs;
  if (done) asked_ = DriverRequest::None, by_itself_ = false;
  return asked_;
}

bool PressDetector::pressed(bool down, uint32_t now_ms) {
  if (down != last_) {
    last_ = down;
    since_ = now_ms;
  }
  if (last_ == settled_ || now_ms - since_ < (settled_ ? kButtonRestMs : kButtonHoldMs)) return false;
  settled_ = last_;
  return settled_;
}

}  // namespace chaka
