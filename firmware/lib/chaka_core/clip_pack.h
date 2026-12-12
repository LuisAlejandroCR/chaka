// clip_pack.h: reads the clip pack of the car screen: 12 rendered clips as JPEG frames behind one index.
// Pure logic (no Arduino): the gateway maps the "clips" flash partition and hands it here; an erased or damaged
// partition is refused, and the gateway falls back to the drawn screen.
//
// Layout, little-endian: header (32 bytes), clip table (8 bytes each), frame table (8 bytes each), JPEG data.
//   header  magic "CHKCLIP1" | u16 width | u16 height | u8 fps | u8 clips | u16 frames | u32 total size
//           | u32 CRC-32 of both tables | 8 bytes 0
//   clip    u8 id (ClipId) | u8 0 | u16 first frame | u16 frame count | u16 0
//   frame   u32 offset from the start of the pack | u32 length (bits 0-30), bit 31 = exit: this frame looks like frame
//           0 of its clip, so a loop can be left here without a jump
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace chaka {

enum class ClipId : uint8_t {
  Intro = 0, HomeLoop, HomeToAuto, AutoLoop, AutoToStop, StopLoop, StopToAuto, Warning, ToUnsure, UnsureLoop,
  AutoToDriver, StopToDriver
};
constexpr uint8_t kClipCount = 12;
constexpr size_t kPackHeaderLen = 32;
constexpr size_t kPackEntryLen = 8;

const char* clip_name(ClipId c);

enum class PackError : uint8_t { None, Short, Magic, Shape, Crc, Clip, Frame };
const char* pack_error_name(PackError e);

class ClipPack {
 public:
  // data must stay mapped while the pack is used. capacity: how many bytes can be read from it.
  PackError open(const uint8_t* data, size_t capacity);
  bool ok() const { return data_ != nullptr; }
  uint16_t width() const { return width_; }
  uint16_t height() const { return height_; }
  uint8_t fps() const { return fps_; }
  uint32_t size() const { return size_; }
  uint16_t count(ClipId c) const { return count_[static_cast<uint8_t>(c)]; }
  // True when the clip can be left at this frame without a jump.
  bool exit_at(ClipId c, uint16_t frame) const;
  // The JPEG of a frame; null when the frame does not exist.
  const uint8_t* jpeg(ClipId c, uint16_t frame, size_t& len) const;

 private:
  const uint8_t* entry(ClipId c, uint16_t frame) const;
  const uint8_t* data_ = nullptr;
  const uint8_t* frames_ = nullptr;
  uint16_t width_ = 0, height_ = 0;
  uint8_t fps_ = 0;
  uint32_t size_ = 0;
  uint16_t first_[kClipCount] = {}, count_[kClipCount] = {};
};

}  // namespace chaka
