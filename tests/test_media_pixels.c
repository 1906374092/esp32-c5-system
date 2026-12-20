#include "media/pixels.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 240, H = 320, PAD = 0xdead };
static uint16_t sensor[W * H], rotated[W * H], tmp[W * H];
static uint16_t screen[480 * 320 + 2];

static void orientation(void)
{
    for (int i = 0; i < W * H; ++i) sensor[i] = (uint16_t)(i * 43 + 17);
    rotate565(sensor, rotated, W, H);
    assert(rotated[0] == sensor[W - 1]);
    assert(rotated[H - 1] == sensor[W * H - 1]);
    assert(rotated[H * (W - 1)] == sensor[0]);
    assert(rotated[W * H - 1] == sensor[W * (H - 1)]);
    rotate565(rotated, tmp, H, W);
    rotate565(tmp, rotated, W, H);
    rotate565(rotated, tmp, H, W);
    assert(!memcmp(sensor, tmp, sizeof sensor));
}

static void rectangles(void)
{
    rect_t land = centered(W, H, 480, 320);
    assert(land.x == 0 && land.y == 80 && land.w == 240 && land.h == 160);
    rect_t port = centered(W, H, 320, 480);
    assert(port.x == 13 && port.y == 0 && port.w == 213 && port.h == 320);
    rect_t square = centered(W, H, 80, 80);
    assert(square.x == 0 && square.y == 40 && square.w == W && square.h == W);
    srand(42);
    for (int i = 0; i < 100000; ++i) {
        int w = 1 + rand() % 8192, h = 1 + rand() % 8192;
        int aw = 1 + rand() % 480, ah = 1 + rand() % 480;
        rect_t r = centered(w, h, aw, ah);
        assert(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0);
        assert(r.x + r.w <= w && r.y + r.h <= h);
        assert(r.w == w || r.h == h);
        assert(abs(w - r.w - 2 * r.x) <= 1 && abs(h - r.h - 2 * r.y) <= 1);
        assert(abs(r.w * ah - r.h * aw) <= (aw > ah ? aw : ah));
    }
}

static void scale(int w, int h, bool cover)
{
    rect_t from = {0, 0, W, H};
    rect_t to = {0, 0, w, h};
    if (cover) from = centered(W, H, w, h);
    else to = centered(w, h, W, H);
    for (int i = 0; i < w * h + 2; ++i) screen[i] = PAD;
    scale565(sensor, W, from, screen + 1, w, to);
    assert(screen[0] == PAD && screen[w * h + 1] == PAD);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint16_t got = screen[1 + y * w + x];
            if (x < to.x || x >= to.x + to.w || y < to.y || y >= to.y + to.h) {
                assert(got == PAD);
                continue;
            }
            // Independent reference using each destination pixel's center.
            int sx = from.x + (int)((x + 0.5 - to.x) * from.w / to.w);
            int sy = from.y + (int)((y + 0.5 - to.y) * from.h / to.h);
            assert(got == sensor[sy * W + sx]);
        }
    }
}

int main(void)
{
    orientation();
    rectangles();
    int size[][2] = {{480,320}, {320,480}, {320,240}, {240,320}, {80,80},
                     {275,153}, {1,1}, {1,480}, {480,1}};
    for (size_t i = 0; i < sizeof size / sizeof size[0]; ++i) {
        scale(size[i][0], size[i][1], true);
        scale(size[i][0], size[i][1], false);
    }
    puts("PASS: sensor rotation, 100000 crop bounds, thumbnails and both wallpaper orientations");
    return 0;
}
