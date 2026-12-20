#pragma once
#include <stdbool.h>
#include <stdint.h>

// Fit or crop without changing the pixel aspect ratio. Use the very same
// source rectangles for the preview and the two stored wallpaper images.
typedef struct {
    int x, y, w, h;
} rect_t;

static inline rect_t centered(int w, int h, int aspect_w, int aspect_h)
{
    rect_t r = {0, 0, w, h};
    if (w * aspect_h > h * aspect_w) {
        r.w = (h * aspect_w + aspect_h / 2) / aspect_h;
        if (r.w < 1) r.w = 1;
        r.x = (w - r.w) / 2;
    } else {
        r.h = (w * aspect_h + aspect_w / 2) / aspect_w;
        if (r.h < 1) r.h = 1;
        r.y = (h - r.h) / 2;
    }
    return r;
}

// Nearest-neighbor scaling on the single-core C5. Precompute x once per
// column to avoid a division for every pixel. Targets are at most 480 wide.
static inline void scale565(const uint16_t *src, int pitch, rect_t from,
                            uint16_t *dst, int stride, rect_t to)
{
    uint16_t xs[480];
    for (int x = 0; x < to.w; ++x)
        xs[x] = from.x + (2 * x + 1) * from.w / (2 * to.w);
    for (int y = 0; y < to.h; ++y) {
        int sy = from.y + (2 * y + 1) * from.h / (2 * to.h);
        const uint16_t *row = src + sy * pitch;
        uint16_t *out = dst + (to.y + y) * stride + to.x;
        for (int x = 0; x < to.w; ++x) out[x] = row[xs[x]];
    }
}

// Identical coordinate transform to the landscape touch mapping in board.c.
static inline void rotate565(const uint16_t *src, uint16_t *dst, int w, int h)
{
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            dst[(w - 1 - x) * h + y] = src[y * w + x];
}
