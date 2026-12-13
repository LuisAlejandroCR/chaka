// clip_pack.cpp: checks and reads the index of the clip pack. Every offset is checked once when the pack is opened,
// so a frame handed to the decoder always lies inside the partition.
#include "clip_pack.h"

#include <string.h>

namespace chaka {
namespace {

constexpr uint32_t kExitBit = 0x80000000u;

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t u32(const uint8_t* p) { return u16(p) | static_cast<uint32_t>(u16(p + 2)) << 16; }

uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  while (n--) {
    c ^= *p++;
    for (int i = 0; i < 8; ++i) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

}  // namespace

const char* clip_name(ClipId c) {
  static const char* const kNames[kClipCount] = {"intro", "home_loop", "home_to_auto", "auto_loop", "auto_to_stop", "stop_loop",
                                                 "stop_to_auto", "warning", "to_unsure", "unsure_loop", "auto_to_driver", "stop_to_driver"};
  const uint8_t i = static_cast<uint8_t>(c);
  return i < kClipCount ? kNames[i] : "?";
}

const char* pack_error_name(PackError e) {
  switch (e) {
    case PackError::None: return "ok";
    case PackError::Short: return "too short";
    case PackError::Magic: return "no pack (empty partition?)";
    case PackError::Shape: return "bad header";
    case PackError::Crc: return "damaged index";
    case PackError::Clip: return "clip missing";
    case PackError::Frame: return "bad frame";
  }
  return "?";
}

PackError ClipPack::open(const uint8_t* data, size_t capacity) {
  data_ = nullptr;
  if (data == nullptr || capacity < kPackHeaderLen) return PackError::Short;
  if (memcmp(data, "CHKCLIP1", 8) != 0) return PackError::Magic;
  width_ = u16(data + 8);
  height_ = u16(data + 10);
  fps_ = data[12];
  const uint8_t clips = data[13];
  const uint16_t frames = u16(data + 14);
  size_ = u32(data + 16);
  const size_t index_len = kPackEntryLen * (static_cast<size_t>(clips) + frames);
  if (width_ == 0 || height_ == 0 || fps_ == 0 || clips != kClipCount || size_ > capacity || kPackHeaderLen + index_len > size_) return PackError::Shape;
  if (crc32(data + kPackHeaderLen, index_len) != u32(data + 20)) return PackError::Crc;

  memset(count_, 0, sizeof(count_));
  for (uint8_t i = 0; i < clips; ++i) {
    const uint8_t* e = data + kPackHeaderLen + kPackEntryLen * i;
    const uint16_t first = u16(e + 2), count = u16(e + 4);
    if (e[0] >= kClipCount || count_[e[0]] != 0 || count == 0 || first + count > frames) return PackError::Clip;
    first_[e[0]] = first;
    count_[e[0]] = count;
  }
  frames_ = data + kPackHeaderLen + kPackEntryLen * clips;
  for (uint16_t i = 0; i < frames; ++i) {
    const uint32_t at = u32(frames_ + kPackEntryLen * i), len = u32(frames_ + kPackEntryLen * i + 4) & ~kExitBit;
    if (len < 4 || at < kPackHeaderLen + index_len || at > size_ || len > size_ - at) return PackError::Frame;
    if (data[at] != 0xFF || data[at + 1] != 0xD8) return PackError::Frame;  // every JPEG starts with FF D8
  }
  data_ = data;
  return PackError::None;
}

const uint8_t* ClipPack::entry(ClipId c, uint16_t frame) const {
  const uint8_t i = static_cast<uint8_t>(c);
  if (!ok() || i >= kClipCount || frame >= count_[i]) return nullptr;
  return frames_ + kPackEntryLen * (static_cast<size_t>(first_[i]) + frame);
}

bool ClipPack::exit_at(ClipId c, uint16_t frame) const {
  const uint8_t* e = entry(c, frame);
  return e != nullptr && (frame == 0 || (u32(e + 4) & kExitBit) != 0);
}

const uint8_t* ClipPack::jpeg(ClipId c, uint16_t frame, size_t& len) const {
  const uint8_t* e = entry(c, frame);
  len = e ? u32(e + 4) & ~kExitBit : 0;
  return e ? data_ + u32(e) : nullptr;
}

}  // namespace chaka
