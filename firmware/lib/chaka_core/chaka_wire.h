// chaka_wire.h: the UDP wire format between the ESP32-S3 gateway and the QNX side ("chaka-udp v1").
// One datagram carries one message. Little-endian. Pure C++, no Arduino: tested on the host.
// Not cannelloni and not slcan: a small format of our own; the byte layout is in this file.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace chaka {

constexpr uint8_t kMagic0 = 'C';
constexpr uint8_t kMagic1 = 'H';
constexpr uint8_t kVersion = 1;
constexpr size_t kHeaderLen = 8;   // magic(2) version(1) type(1) seq(4)
constexpr size_t kFrameLen = 13;   // id(4) dlc(1) data(8)
constexpr size_t kStatusLen = 20;  // bus_state(1) tx_err(1) rx_err(1) pad(1) rx(4) tx(4) dropped(4) uptime(4)
constexpr size_t kMaxMsgLen = kHeaderLen + kStatusLen;

// Bit 31 of the id word marks a 29-bit extended identifier, bit 30 a remote frame.
constexpr uint32_t kIdExtended = 0x80000000u;
constexpr uint32_t kIdRemote = 0x40000000u;
constexpr uint32_t kIdMask = 0x1FFFFFFFu;

enum class MsgType : uint8_t {
  Hello = 1,   // QNX -> gateway: subscribe and keep alive. No payload.
  CanRx = 2,   // gateway -> QNX: a frame seen on the bus.
  CanTx = 3,   // QNX -> gateway: put this frame on the bus.
  Status = 4,  // gateway -> QNX: bus state and counters, once per second.
};

struct CanFrame {
  uint32_t id = 0;  // 11 or 29 bits, without flag bits
  bool extended = false;
  bool remote = false;
  uint8_t dlc = 0;  // 0..8
  uint8_t data[8] = {0};
};

enum class BusState : uint8_t { Stopped = 0, Running = 1, Recovering = 2, BusOff = 3 };

struct GatewayStatus {
  BusState bus_state = BusState::Stopped;
  uint8_t tx_err = 0;  // TEC, saturated to 255
  uint8_t rx_err = 0;  // REC, saturated to 255
  uint32_t rx_frames = 0;
  uint32_t tx_frames = 0;
  uint32_t dropped = 0;  // frames that could not be forwarded (no subscriber or a full queue)
  uint32_t uptime_ms = 0;
};

enum class DecodeError : uint8_t { None = 0, TooShort, BadMagic, BadVersion, BadType, BadLength, BadDlc };

struct Message {
  MsgType type = MsgType::Hello;
  uint32_t seq = 0;
  CanFrame frame;        // valid for CanRx and CanTx
  GatewayStatus status;  // valid for Status
};

// Each encoder writes into out (at least kMaxMsgLen bytes) and returns the length written, or 0 on bad input.
size_t encode_hello(uint32_t seq, uint8_t* out, size_t cap);
size_t encode_frame(MsgType type, uint32_t seq, const CanFrame& f, uint8_t* out, size_t cap);
size_t encode_status(uint32_t seq, const GatewayStatus& s, uint8_t* out, size_t cap);

DecodeError decode(const uint8_t* buf, size_t len, Message& out);
const char* decode_error_name(DecodeError e);

}  // namespace chaka
