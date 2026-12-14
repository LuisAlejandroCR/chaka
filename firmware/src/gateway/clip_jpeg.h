// clip_jpeg.h: reads one JPEG of the clips and gives its blocks before they turn into RGB, so the screen converts each pixel
// once. Only 4:2:0, which is how the clips are made. Plain C, no Arduino: the same code runs on a computer.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Copies up to n bytes of the JPEG to out, or skips them when out is null. Returns how many there were.
typedef uint32_t (*ClipJpegRead)(void* ctx, uint8_t* out, uint32_t n);
// The block of 16x16 pixels at (x, y): four 8x8 blocks of Y, one of Cb and one of Cr. They come left to right, top to bottom.
typedef void (*ClipJpegBlock)(void* ctx, const int16_t* ycc, int x, int y);

// 0 when every block was given; otherwise the error of the decoder (JRESULT). pool is its work memory, 4-byte aligned.
int clip_jpeg(ClipJpegRead read, ClipJpegBlock block, void* ctx, int width, int height, void* pool, size_t pool_len);

#ifdef __cplusplus
}
#endif
