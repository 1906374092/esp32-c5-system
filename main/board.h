#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "qg_buttons.h"

#ifdef __cplusplus
extern "C" {
#endif

// One UI task owns init, orientation, flush, backlight and input.
// Starts in landscape (480x320) with the backlight off for the first draw.
esp_err_t board_init(void);
esp_err_t board_rotate(bool landscape);
void board_brightness(uint8_t percent);
bool board_touch(int *x, int *y);
// Initialize after board_init. The UI drains complete gestures without waiting.
esp_err_t board_buttons_init(void);
qg_button_event_t board_button_next(void);
void board_button_hold_ms(unsigned ms);
// Single producer. Swaps a disposable RGB565 DMA strip in place. The same
// task must drain before reusing its memory, rotating, or finishing the frame.
esp_err_t board_flush(int x, int y, int w, int h, uint16_t *pixels);
esp_err_t board_flush_wait(void);

// Run on the storage task. Mounts an existing FAT volume at /sdcard only.
esp_err_t board_mount_sd(void);
bool board_sd_ready(void);
void board_sd_guard(bool stop);
esp_err_t board_unmount_sd(void);
i2c_master_bus_handle_t board_i2c(void);
esp_err_t board_amp(bool on);
esp_err_t board_rtc_set(const struct tm *value);
// Local time as stored by PCF85063. No time is fabricated on oscillator loss.
bool board_rtc_read(struct tm *out);
#ifdef QG_ACCEPTANCE
bool board_rtc_set_if_invalid(const struct tm *value);
#endif
// -1 if no battery is present or the reading is unavailable.
int board_battery_percent(void);
bool board_charging(void);
bool board_external_power(void);

#ifdef __cplusplus
}
#endif
