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
  if (!is(f, kIdTakeoverDecision, 3) || f.data[0] > 2 || f.data[1] > 8) return false;
  out.decision = static_cast<Takeover>(f.data[0]);
  out.reason = static_cast<TakeoverReason>(f.data[1]);
  out.counter = f.data[2];
  return true;
}

bool shows_undelivered(const TakeoverDecision& d) {
  return d.decision == Takeover::Driver || d.decision == Takeover::Stop;
}

const char* takeover_name(Takeover d) {
  switch (d) {
    case Takeover::Driver: return "DRIVER";
    case Takeover::Auto: return "AUTO";
    case Takeover::Stop: return "STOP";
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
  }
  return "?";
}

}  // namespace chaka
