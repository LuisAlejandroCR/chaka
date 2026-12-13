// takeover_frames.cpp: pack/unpack of the takeover demo CAN frames (see takeover_frames.h). Little-endian.
#include "takeover_frames.h"

namespace chaka {
namespace {

CanFrame make(uint32_t id, uint8_t dlc) {
  CanFrame f;
  f.id = id;
  f.dlc = dlc;
  return f;
}

bool is(const CanFrame& f, uint32_t id, uint8_t dlc) { return !f.extended && !f.remote && f.id == id && f.dlc == dlc; }

bool is_fault(uint8_t reason) {
  return reason >= static_cast<uint8_t>(TakeoverReason::CarSilent) && reason <= static_cast<uint8_t>(TakeoverReason::LowConfidence);
}

}  // namespace

CanFrame pack(const CarStatus& s) {
  CanFrame f = make(kIdCarStatus, 7);
  f.data[0] = static_cast<uint8_t>(s.laser_mm);
  f.data[1] = static_cast<uint8_t>(s.laser_mm >> 8);
  f.data[2] = static_cast<uint8_t>(s.ultrasonic_mm);
  f.data[3] = static_cast<uint8_t>(s.ultrasonic_mm >> 8);
  f.data[4] = s.flags;
  f.data[5] = static_cast<uint8_t>(s.driver);
  f.data[6] = s.counter;
  return f;
}

CanFrame pack(const PilotStatus& s) {
  CanFrame f = make(kIdPilotStatus, 2);
  f.data[0] = s.confidence_pct;
  f.data[1] = s.counter;
  return f;
}

CanFrame pack(const TakeoverDecision& s) {
  CanFrame f = make(kIdTakeoverDecision, 3);
  f.data[0] = static_cast<uint8_t>(s.decision);
  f.data[1] = static_cast<uint8_t>(s.reason);
  f.data[2] = s.counter;
  if (s.decision == Takeover::TakeOver) f.data[3] = static_cast<uint8_t>((s.seconds_left & 0x7F) | (s.raised ? kRaised : 0));
  else if (s.decision == Takeover::Driver) f.data[3] = static_cast<uint8_t>(s.still_wrong);
  if (f.data[3] != 0) f.dlc = 4;
  return f;
}

bool unpack(const CanFrame& f, CarStatus& out) {
  if (!is(f, kIdCarStatus, 7) || f.data[5] > 2) return false;
  out.laser_mm = static_cast<uint16_t>(f.data[0] | (f.data[1] << 8));
  out.ultrasonic_mm = static_cast<uint16_t>(f.data[2] | (f.data[3] << 8));
  out.flags = f.data[4];
  out.driver = static_cast<DriverRequest>(f.data[5]);
  out.counter = f.data[6];
  return true;
}

bool unpack(const CanFrame& f, PilotStatus& out) {
  if (!is(f, kIdPilotStatus, 2) || f.data[0] > 100) return false;
  out.confidence_pct = f.data[0];
  out.counter = f.data[1];
  return true;
}

bool unpack(const CanFrame& f, TakeoverDecision& out) {
  const bool longer = is(f, kIdTakeoverDecision, 4);
  if ((!longer && !is(f, kIdTakeoverDecision, 3)) || f.data[0] > 3 || f.data[1] > 9) return false;
  TakeoverDecision d;
  d.decision = static_cast<Takeover>(f.data[0]);
  d.reason = static_cast<TakeoverReason>(f.data[1]);
  d.counter = f.data[2];
  if (d.decision == Takeover::TakeOver) {
    d.seconds_left = longer ? f.data[3] & 0x7F : 0;
    d.raised = longer && (f.data[3] & kRaised);
    if (d.seconds_left == 0 || !is_fault(f.data[1])) return false;  // a warning with no end, or about nothing
  } else if (longer) {
    if (d.decision != Takeover::Driver || !is_fault(f.data[3])) return false;
    d.still_wrong = static_cast<TakeoverReason>(f.data[3]);
  }
  out = d;
  return true;
}

bool button_gives_back(const TakeoverDecision& d) {
  return d.decision == Takeover::Driver && d.still_wrong == TakeoverReason::None &&
         (d.reason == TakeoverReason::DriverTook || d.reason == TakeoverReason::NobodyTook);
}

bool shows_undelivered(const TakeoverDecision& d) {
  return d.decision == Takeover::Driver || d.decision == Takeover::Stop;
}

const char* takeover_name(Takeover d) {
  switch (d) {
    case Takeover::Driver: return "DRIVER";
    case Takeover::Auto: return "AUTO";
    case Takeover::Stop: return "STOP";
    case Takeover::TakeOver: return "TAKEOVER";
  }
  return "?";
}

const char* takeover_reason_name(TakeoverReason r) {
  switch (r) {
    case TakeoverReason::None: return "none";
    case TakeoverReason::DriverTook: return "driver took over";
    case TakeoverReason::CarSilent: return "car silent";
    case TakeoverReason::SensorMissing: return "sensor missing";
    case TakeoverReason::SensorsDisagree: return "sensors disagree";
    case TakeoverReason::PilotSilent: return "pilot silent";
    case TakeoverReason::LowConfidence: return "low confidence";
    case TakeoverReason::Obstacle: return "obstacle ahead";
    case TakeoverReason::PathClear: return "path clear";
    case TakeoverReason::NobodyTook: return "nobody took over";
  }
  return "?";
}

}  // namespace chaka
