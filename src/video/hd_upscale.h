// SPDX-License-Identifier: MIT
#ifndef RD_HD_UPSCALE_H
#define RD_HD_UPSCALE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Multi-threaded edge-directed HD pixel-art upscaler (xBR-inspired, 2x / 3x / 4x).
   Transforms native 0xRRGGBBAA arcade frames into smooth, razor-sharp HD textures
   with diagonal/2:1 slope reconstruction and subtle micro-detail contrast enhancement.
   `scale` must be 2, 3, or 4. `dst` must hold (src_w * scale) * (src_h * scale) pixels. */
void rd_hd_upscale(const uint32_t *src, int src_w, int src_h,
                   uint32_t *dst, int scale);

#ifdef __cplusplus
}
#endif

#endif
