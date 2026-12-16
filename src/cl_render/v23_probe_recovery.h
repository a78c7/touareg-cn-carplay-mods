/* SPDX-License-Identifier: CC-BY-NC-SA-4.0 */
#ifndef V23_PROBE_RECOVERY_H
#define V23_PROBE_RECOVERY_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define V23_PROBE_W 160
#define V23_PROBE_H 64
#define V23_PROBE_BYTES (V23_PROBE_W * V23_PROBE_H * 4u)

/* Only the decoder owns this synchronized linear pixmap. Sample the region
 * actually written by this blit, excluding any stale letterbox margins.
 * QNX little-endian RGBX8888 bytes are B,G,R,X. Never assume alignment. */
static inline int v23_resample_map(uint8_t *out, size_t out_size,
        const uint8_t *src, size_t size, int w, int h, int stride, int rgb565,
        int x, int y, int dw, int dh) {
    if (!src || !out || out_size < V23_PROBE_BYTES || w <= 0 || h <= 0 ||
        stride <= 0 || (rgb565 != 0 && rgb565 != 1) ||
        x < 0 || y < 0 || dw <= 0 || dh <= 0 ||
        dw > w || dh > h || x > w - dw || y > h - dh) return 0;
    const int bpp = rgb565 ? 2 : 4;
    if (w > stride / bpp || (size_t)h > size / (size_t)stride) return 0;
    /* Keep center-coordinate products in 32 bits even on ARMv7. */
    if (dw > INT32_MAX / (2 * V23_PROBE_W) || dh > INT32_MAX / (2 * V23_PROBE_H)) return 0;
    for (int j = 0; j < V23_PROBE_H; ++j) {
        int sy = y + ((2*j + 1) * dh) / (2 * V23_PROBE_H);
        const uint8_t *row = src + (size_t)sy * (size_t)stride;
        for (int i = 0; i < V23_PROBE_W; ++i, out += 4) {
            int sx = x + ((2*i + 1) * dw) / (2 * V23_PROBE_W);
            const uint8_t *p = row + sx * bpp;
            if (!rgb565) {
                memcpy(out, p, 4);
            } else {
                unsigned v = p[0] | ((unsigned)p[1] << 8);
                unsigned b = v & 31u, g = (v >> 5) & 63u, r = v >> 11;
                out[0] = (uint8_t)((b << 3) | (b >> 2));
                out[1] = (uint8_t)((g << 2) | (g >> 4));
                out[2] = (uint8_t)((r << 3) | (r >> 2));
                out[3] = 255;
            }
        }
    }
    return 1;
}
#endif
