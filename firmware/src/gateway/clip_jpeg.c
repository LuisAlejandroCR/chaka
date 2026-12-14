// clip_jpeg.c: the JPEG decoder that ships inside LovyanGFX (TJpgDec, by ChaN), without its last step: it hands over Y, Cb
// and Cr instead of writing RGB. The library is used as it is, under other names, to reach the functions it keeps for itself.
#include "clip_jpeg.h"

#define lgfx_jd_prepare clip_jd_prepare
#define lgfx_jd_decomp clip_jd_decomp
#include <lgfx/utility/lgfx_tjpgd.c>

int clip_jpeg(ClipJpegRead read, ClipJpegBlock block, void* ctx, int width, int height, void* pool, size_t pool_len) {
  lgfxJdec d;
  JRESULT e = clip_jd_prepare(&d, read, pool, pool_len, ctx);
  if (e != JDR_OK) return e;
  if (d.width != width || d.height != height || d.msx != 2 || d.msy != 2 || d.comps_in_frame != 3) return JDR_FMT2;
  d.scale = 0;
  d.dcv[0] = d.dcv[1] = d.dcv[2] = 0;
  uint32_t left = d.nrst, turn = 0;  // blocks until the next restart mark
  for (int y = 0; y < height; y += 16) {
    for (int x = 0; x < width; x += 16) {
      if (d.nrst && left-- == 0) {
        if ((e = restart(&d, turn++)) != JDR_OK) return e;
        left = d.nrst - 1;
      }
      if ((e = mcu_load(&d)) != JDR_OK) return e;
      block(ctx, d.mcubuf, x, y);
    }
  }
  return JDR_OK;
}
