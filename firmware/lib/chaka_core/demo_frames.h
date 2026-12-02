// demo_frames.h: the CAN frames of the chaka bench demo (BMS simulator, QNX charge guard, gateway screen).
// These identifiers and layouts are OUR OWN demo protocol. They do not follow any vendor or standard BMS
// protocol, and the README must not say they do. Pure C++, tested on the host. Documented in docs/PROTOCOL.md.
#pragma once

#include <stdint.h>

#include "wire.h"

namespace chaka {

// 11-bit identifiers. Lower id = higher priority on the bus.
constexpr uint32_t kIdBmsStatus = 0x110;      // BMS -> all, every 100 ms
constexpr uint32_t kIdBmsLimits = 0x111;      // BMS -> all, every 500 ms
constexpr uint32_t kIdBmsAck = 0x112;         // BMS -> charger, answer to every charge request
constexpr uint32_t kIdChargeRequest = 0x210;  // QNX (through the gateway) -> BMS
constexpr uint32_t kIdGuardDecision = 0x220;  // QNX (through the gateway) -> all, every 200 ms

enum class BmsState : uint8_t { Boot = 0, Ready = 1, Charging = 2, Fault = 3 };

// Fault bits of BmsLimits::faults.
constexpr uint8_t kFaultOverTemp = 0x01;
constexpr uint8_t kFaultOverVoltage = 0x02;
constexpr uint8_t kFaultCellImbalance = 0x04;

struct BmsStatus {
  BmsState state = BmsState::Boot;
  uint8_t soc_pct = 0;          // 0..100
  uint16_t pack_dv = 0;         // pack voltage, 0.1 V
  int16_t current_da = 0;       // pack current, 0.1 A, positive = charging
  int16_t max_temp_c = 0;       // hottest cell, °C (sent as +40 offset, range -40..215)
  uint8_t counter = 0;          // rolling alive counter, +1 per frame
};

struct BmsLimits {
  uint16_t max_charge_dv = 0;   // 0.1 V
  uint16_t max_charge_da = 0;   // 0.1 A
  uint8_t faults = 0;           // kFault* bits
};

enum class ChargeCmd : uint8_t { Stop = 0, Start = 1 };

struct ChargeRequest {
  ChargeCmd cmd = ChargeCmd::Stop;
  uint16_t current_da = 0;      // requested current, 0.1 A
  uint8_t counter = 0;          // echoed back in BmsAck
};

enum class AckResult : uint8_t { Accept = 0, Reject = 1 };

struct BmsAck {
  uint8_t counter = 0;          // the ChargeRequest counter being answered
  AckResult result = AckResult::Reject;
  uint8_t faults = 0;           // why, when rejected
};

enum class Decision : uint8_t { Block = 0, Allow = 1, Unknown = 2 };

// Why QNX decided what it decided. Shown on the gateway screen.
enum class Reason : uint8_t {
  None = 0,
  BmsSilent = 1,      // no BmsStatus within the freshness window
  BmsFault = 2,       // BMS reports a fault
  BmsRejected = 3,    // BMS answered the request with Reject
  NoAck = 4,          // BMS did not answer the request in time
  Full = 5,           // SoC at 100 %
  Handshake = 6,      // fresh status and accepted request: the mutual recognition holds
  GatewayLost = 7,    // the guard lost the gateway (set by the gateway's own screen logic)
};

struct GuardDecision {
  Decision decision = Decision::Unknown;
  Reason reason = Reason::None;
  uint8_t counter = 0;
};

CanFrame pack(const BmsStatus& s);
CanFrame pack(const BmsLimits& s);
CanFrame pack(const ChargeRequest& s);
CanFrame pack(const BmsAck& s);
CanFrame pack(const GuardDecision& s);

// Each unpack checks the id and the dlc; it returns false and leaves out untouched otherwise.
bool unpack(const CanFrame& f, BmsStatus& out);
bool unpack(const CanFrame& f, BmsLimits& out);
bool unpack(const CanFrame& f, ChargeRequest& out);
bool unpack(const CanFrame& f, BmsAck& out);
bool unpack(const CanFrame& f, GuardDecision& out);

const char* decision_name(Decision d);
const char* reason_name(Reason r);
const char* bms_state_name(BmsState s);

// Freshness of a periodic message: alive while the last one arrived less than window_ms ago.
// Never seen counts as stale. Wrap-safe with 32-bit millis().
class Freshness {
 public:
  explicit Freshness(uint32_t window_ms) : window_ms_(window_ms) {}
  void seen(uint32_t now_ms) { last_ms_ = now_ms; ever_ = true; }
  bool alive(uint32_t now_ms) const { return ever_ && (now_ms - last_ms_) < window_ms_; }
  bool ever() const { return ever_; }
  uint32_t age_ms(uint32_t now_ms) const { return ever_ ? now_ms - last_ms_ : UINT32_MAX; }
  void reset() { ever_ = false; }

 private:
  uint32_t window_ms_;
  uint32_t last_ms_ = 0;
  bool ever_ = false;
};

}  // namespace chaka
