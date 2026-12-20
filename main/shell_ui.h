#pragma once
#include "shell_model.h"
#include "qg_buttons.h"
#include <time.h>

typedef struct {
    bool rtc_valid, fault, sd_checked, sd_ok, sd_tested, charging, external_power;
    struct tm local;
    int battery;
    uint8_t flash_mb, ram_mb;
    char version[36], sd_status[52];
    uint64_t sd_free, sd_total;
} system_info_t;

/* All callbacks run on the display task. Coordinates use the current logical orientation. */
typedef void (*ui_scanline_t)(uint16_t *dst,int x,int y,int width);
void ui_render_idle(void);
unsigned ui_poll_ms(void);
void ui_capture(int x,int y,int width,int height,const uint16_t *pixels);
typedef struct {
    bool (*rotate)(bool landscape);
    void (*backlight)(uint8_t percent);
    bool (*paint)(int x,int y,int w,int h,ui_scanline_t fill);
} ui_platform_t;

bool qg_storage(bool mount);
bool qg_option_get(const char *key, uint8_t *value);
bool qg_option_set(const char *key, uint8_t value);

void ui_init(shell_model_t *state, const ui_platform_t *platform, int64_t now);
void ui_update(const system_info_t *info, int64_t now);
void ui_button(qg_button_event_t event,int64_t now);
void ui_pointer(bool down, int x, int y, int64_t now);
const char *ui_page(void);

#ifdef QG_DIAGNOSTICS
void ui_setup_network(void);
#endif
