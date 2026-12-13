// chaka_wire.cpp: encoder and decoder of chaka-udp v1 (see chaka_wire.h). Every length is checked before a byte is read.
#include "chaka_wire.h"

#include <string.h>

namespace chaka {
namespace {

void put_u32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t get_u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void put_header(uint8_t* p, MsgType type, uint32_t seq) {
  p[0] = kMagic0;
  p[1] = kMagic1;
  p[2] = kVersion;
  p[3] = static_cast<uint8_t>(type);
  put_u32(p + 4, seq);
}

size_t payload_len(MsgType t) {
  switch (t) {
    case MsgType::Hello: return 0;
    case MsgType::CanRx:
    case MsgType::CanTx: return kFrameLen;
    case MsgType::Status: return kStatusLen;
  }
  return 0;
}

bool known_type(uint8_t t) { return t >= 1 && t <= 4; }

}  // namespace

size_t encode_hello(uint32_t seq, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < kHeaderLen) return 0;
  put_header(out, MsgType::Hello, seq);
  return kHeaderLen;
}

size_t encode_frame(MsgType type, uint32_t seq, const CanFrame& f, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < kHeaderLen + kFrameLen) return 0;
  if (type != MsgType::CanRx && type != MsgType::CanTx) return 0;
  if (f.dlc > 8) return 0;
  const uint32_t limit = f.extended ? kIdMask : 0x7FFu;
  if (f.id > limit) return 0;
  put_header(out, type, seq);
  uint32_t word = f.id;
  if (f.extended) word |= kIdExtended;
  if (f.remote) word |= kIdRemote;
  put_u32(out + kHeaderLen, word);
  out[kHeaderLen + 4] = f.dlc;
  memset(out + kHeaderLen + 5, 0, 8);
  if (!f.remote) memcpy(out + kHeaderLen + 5, f.data, f.dlc);
  return kHeaderLen + kFrameLen;
}

size_t encode_status(uint32_t seq, const GatewayStatus& s, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < kHeaderLen + kStatusLen) return 0;
  put_header(out, MsgType::Status, seq);
  uint8_t* p = out + kHeaderLen;
  p[0] = static_cast<uint8_t>(s.bus_state);
  p[1] = s.tx_err;
  p[2] = s.rx_err;
  p[3] = 0;
  put_u32(p + 4, s.rx_frames);
  put_u32(p + 8, s.tx_frames);
  put_u32(p + 12, s.dropped);
  put_u32(p + 16, s.uptime_ms);
  return kHeaderLen + kStatusLen;
}

DecodeError decode(const uint8_t* buf, size_t len, Message& out) {
  if (buf == nullptr || len < kHeaderLen) return DecodeError::TooShort;
  if (buf[0] != kMagic0 || buf[1] != kMagic1) return DecodeError::BadMagic;
  if (buf[2] != kVersion) return DecodeError::BadVersion;
  if (!known_type(buf[3])) return DecodeError::BadType;
  const MsgType type = static_cast<MsgType>(buf[3]);
  if (len != kHeaderLen + payload_len(type)) return DecodeError::BadLength;

  out = Message{};
  out.type = type;
  out.seq = get_u32(buf + 4);
  const uint8_t* p = buf + kHeaderLen;
  if (type == MsgType::CanRx || type == MsgType::CanTx) {
    const uint32_t word = get_u32(p);
    out.frame.extended = (word & kIdExtended) != 0;
    out.frame.remote = (word & kIdRemote) != 0;
    out.frame.id = word & kIdMask;
    if (!out.frame.extended && out.frame.id > 0x7FFu) return DecodeError::BadLength;
    out.frame.dlc = p[4];
    if (out.frame.dlc > 8) return DecodeError::BadDlc;
    if (!out.frame.remote) memcpy(out.frame.data, p + 5, out.frame.dlc);
  } else if (type == MsgType::Status) {
    out.status.bus_state = static_cast<BusState>(p[0]);
    out.status.tx_err = p[1];
    out.status.rx_err = p[2];
    out.status.rx_frames = get_u32(p + 4);
    out.status.tx_frames = get_u32(p + 8);
    out.status.dropped = get_u32(p + 12);
    out.status.uptime_ms = get_u32(p + 16);
  }
  return DecodeError::None;
}

const char* decode_error_name(DecodeError e) {
  switch (e) {
    case DecodeError::None: return "none";
    case DecodeError::TooShort: return "too_short";
    case DecodeError::BadMagic: return "bad_magic";
    case DecodeError::BadVersion: return "bad_version";
    case DecodeError::BadType: return "bad_type";
    case DecodeError::BadLength: return "bad_length";
    case DecodeError::BadDlc: return "bad_dlc";
  }
  return "unknown";
}

}  // namespace chaka
