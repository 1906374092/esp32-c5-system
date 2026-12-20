#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* IDs are persisted. Never renumber or reuse a retired ID. */
typedef uint8_t app_id_t;
enum {
    APP_NONE = 0, APP_AI = 1, APP_SCHEDULE = 2, APP_FOCUS = 3, APP_MUSIC = 4,
    APP_WEATHER = 5, APP_SETTINGS = 6, APP_CAMERA = 7, APP_PHOTOS = 8, APP_MAC_CONTROL = 15,
    SHELL_MAX_APPS = 31, SHELL_HOME_SLOTS = 6, SHELL_PREFS_VERSION = 1,
};

/* Persist only this blob. sleep_s is 0 (never), 30, 120 or 300. */
typedef struct {
    uint32_t known_mask, hidden_mask, new_mask;
    uint16_t version, sleep_s;
    uint8_t landscape, brightness;
    app_id_t home[SHELL_HOME_SLOTS]; /* APP_NONE means empty, settings always last */
} shell_prefs_t;

typedef enum { FOCUS_IDLE, FOCUS_RUNNING, FOCUS_PAUSED, FOCUS_DONE } focus_state_t;
typedef struct {
    shell_prefs_t prefs;
    app_id_t recent[SHELL_MAX_APPS]; /* most recent first */
    uint8_t recent_count;
    focus_state_t focus_state;
    uint8_t focus_minutes;
    int64_t deadline_ms, remaining_ms;
    bool can_undo;
    app_id_t undo_home[SHELL_HOME_SLOTS];
    uint32_t undo_hidden;
} shell_model_t;

/* Pass NULL for defaults. Returns true if prefs should be (re)saved. */
bool shell_init(shell_model_t *s, const shell_prefs_t *saved);
bool shell_init_mask(shell_model_t *s, const shell_prefs_t *saved, uint32_t installed);
bool shell_installed(const shell_model_t *s, app_id_t id);
bool shell_deploy(shell_model_t *s, app_id_t id, bool install);
const char *shell_name(app_id_t id);
bool shell_ready(app_id_t id);
bool shell_hidden(const shell_model_t *s, app_id_t id);
bool shell_new(const shell_model_t *s, app_id_t id);
/* out needs SHELL_MAX_APPS slots. Include hidden apps on the management page. */
int shell_list(const shell_model_t *s, app_id_t *out, bool include_hidden);
int shell_slot(const shell_model_t *s, app_id_t id); /* -1 if unpinned */
/* -1 chooses first free slot (false if full). 0..4 replaces a specific slot. */
bool shell_pin(shell_model_t *s, app_id_t id, int slot);
bool shell_migrate_stock(shell_model_t *s);
bool shell_set_home(shell_model_t *s, const app_id_t home[SHELL_HOME_SLOTS]);
bool shell_unpin(shell_model_t *s, app_id_t id);
bool shell_hide(shell_model_t *s, app_id_t id, bool hide);
bool shell_undo(shell_model_t *s);
bool shell_open(shell_model_t *s, app_id_t id); /* also for preview pages */
bool shell_close(shell_model_t *s, app_id_t id);

/* All timestamps use monotonic milliseconds. Call tick periodically, even off-screen. */
bool shell_focus_select(shell_model_t *s, int minutes);
void shell_focus_start(shell_model_t *s, int64_t now_ms); /* also resumes */
void shell_focus_pause(shell_model_t *s, int64_t now_ms);
void shell_focus_reset(shell_model_t *s);
bool shell_tick(shell_model_t *s, int64_t now_ms); /* true once on expiry */
int shell_focus_seconds(const shell_model_t *s, int64_t now_ms);

#ifdef __cplusplus
}
#endif
