// demo_frames.cpp: pack/unpack of the demo CAN frames (see demo_frames.h). Little-endian multi-byte fields.
#include "demo_frames.h"

namespace chaka {
namespace {

CanFrame make(uint32_t id, uint8_t dlc) {
  CanFrame f;
  f.id = id;
  f.dlc = dlc;
  return f;
}

void put_u16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

uint16_t get_u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool is(const CanFrame& f, uint32_t id, uint8_t dlc) { return !f.extended && !f.remote && f.id == id && f.dlc == dlc; }

}  // namespace

CanFrame pack(const BmsStatus& s) {
  CanFrame f = make(kIdBmsStatus, 8);
  f.data[0] = static_cast<uint8_t>(s.state);
  f.data[1] = s.soc_pct;
  put_u16(f.data + 2, s.pack_dv);
  put_u16(f.data + 4, static_cast<uint16_t>(s.current_da));
  int t = s.max_temp_c + 40;
  if (t < 0) t = 0;
  if (t > 255) t = 255;
  f.data[6] = static_cast<uint8_t>(t);
  f.data[7] = s.counter;
  return f;
}

CanFrame pack(const BmsLimits& s) {
  CanFrame f = make(kIdBmsLimits, 5);
  put_u16(f.data, s.max_charge_dv);
  put_u16(f.data + 2, s.max_charge_da);
  f.data[4] = s.faults;
  return f;
}

CanFrame pack(const ChargeRequest& s) {
  CanFrame f = make(kIdChargeRequest, 4);
  f.data[0] = static_cast<uint8_t>(s.cmd);
  put_u16(f.data + 1, s.current_da);
  f.data[3] = s.counter;
  return f;
}

CanFrame pack(const BmsAck& s) {
  CanFrame f = make(kIdBmsAck, 3);
  f.data[0] = s.counter;
  f.data[1] = static_cast<uint8_t>(s.result);
  f.data[2] = s.faults;
  return f;
}

CanFrame pack(const GuardDecision& s) {
  CanFrame f = make(kIdGuardDecision, 3);
  f.data[0] = static_cast<uint8_t>(s.decision);
  f.data[1] = static_cast<uint8_t>(s.reason);
  f.data[2] = s.counter;
  return f;
}

bool unpack(const CanFrame& f, BmsStatus& out) {
  if (!is(f, kIdBmsStatus, 8) || f.data[0] > 3) return false;
  out.state = static_cast<BmsState>(f.data[0]);
  out.soc_pct = f.data[1];
  out.pack_dv = get_u16(f.data + 2);
  out.current_da = static_cast<int16_t>(get_u16(f.data + 4));
  out.max_temp_c = static_cast<int16_t>(f.data[6]) - 40;
  out.counter = f.data[7];
  return true;
}

bool unpack(const CanFrame& f, BmsLimits& out) {
  if (!is(f, kIdBmsLimits, 5)) return false;
  out.max_charge_dv = get_u16(f.data);
  out.max_charge_da = get_u16(f.data + 2);
  out.faults = f.data[4];
  return true;
}

bool unpack(const CanFrame& f, ChargeRequest& out) {
  if (!is(f, kIdChargeRequest, 4) || f.data[0] > 1) return false;
  out.cmd = static_cast<ChargeCmd>(f.data[0]);
  out.current_da = get_u16(f.data + 1);
  out.counter = f.data[3];
  return true;
}

bool unpack(const CanFrame& f, BmsAck& out) {
  if (!is(f, kIdBmsAck, 3) || f.data[1] > 1) return false;
  out.counter = f.data[0];
  out.result = static_cast<AckResult>(f.data[1]);
  out.faults = f.data[2];
  return true;
}

bool unpack(const CanFrame& f, GuardDecision& out) {
  if (!is(f, kIdGuardDecision, 3) || f.data[0] > 2 || f.data[1] > 7) return false;
  out.decision = static_cast<Decision>(f.data[0]);
  out.reason = static_cast<Reason>(f.data[1]);
  out.counter = f.data[2];
  return true;
}

const char* decision_name(Decision d) {
  switch (d) {
    case Decision::Block: return "BLOCK";
    case Decision::Allow: return "ALLOW";
    case Decision::Unknown: return "UNKNOWN";
  }
  return "?";
}

const char* reason_name(Reason r) {
  switch (r) {
    case Reason::None: return "none";
    case Reason::BmsSilent: return "BMS silent";
    case Reason::BmsFault: return "BMS fault";
    case Reason::BmsRejected: return "BMS rejected";
    case Reason::NoAck: return "no BMS ack";
    case Reason::Full: return "battery full";
    case Reason::Handshake: return "BMS handshake ok";
    case Reason::GatewayLost: return "QNX link lost";
  }
  return "?";
}

const char* bms_state_name(BmsState s) {
  switch (s) {
    case BmsState::Boot: return "BOOT";
    case BmsState::Ready: return "READY";
    case BmsState::Charging: return "CHARGING";
    case BmsState::Fault: return "FAULT";
  }
  return "?";
}

}  // namespace chaka
