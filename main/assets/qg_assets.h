#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(qg_14)
LV_FONT_DECLARE(qg_18)
LV_FONT_DECLARE(qg_24)

/* Straight-alpha BGRA. First APP_AI..APP_PHOTOS, then calculator, device info, library, clock, and two 20px navigation glyphs. */
enum {
    QG_ICON_SIZE = 50,
    QG_ICON_COUNT = 12,
    QG_ICON_BYTES = QG_ICON_SIZE * QG_ICON_SIZE * 4
};

#ifdef __cplusplus
}
#endif
