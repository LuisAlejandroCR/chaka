// clip_frame.h: paints one shot of the car screen: the JPEG of the clip, the word of the scene and its cause, and the
// countdown of TAKE OVER.
// It works strip by strip, so a whole frame is never in memory. No Arduino here: the same code runs on a computer.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "clip_pack.h"
#include "clip_player.h"

constexpr int kFrameW = 320, kFrameH = 240;  // the panel, with or without clips
constexpr int kStripLines = 16;         // one row of JPEG blocks
constexpr size_t kJpegPoolLen = 3900;  // work memory of the decoder, 4-byte aligned

struct FrameMemory {
  uint16_t* strip[2];  // kFrameW x kStripLines each: one is painted while the other one is being sent
  uint8_t* pool;       // kJpegPoolLen
};

// Takes the next strip, top to bottom. The buffer of the previous call must be free again when it returns.
using StripSink = void (*)(void* ctx, const uint16_t* px, size_t count);

// 0 when the whole frame went to the sink; otherwise the error of the decoder (JRESULT), or -1 without a frame. A shot
// with light 0 is black with its words: it never fails, and reads neither the pack nor the pool.
int paint_frame(const chaka::ClipPack& pack, const chaka::Shot& shot, bool swap_rb, const FrameMemory& mem, StripSink sink, void* ctx);
