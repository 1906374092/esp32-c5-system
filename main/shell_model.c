#include "shell_model.h"

#include <string.h>

_Static_assert(sizeof(shell_prefs_t) == 24, "Bump the NVS version when changing the layout");

/* One registry drives enumeration, titles and availability. Duplicate IDs are
 * duplicate switch cases, so an accidental collision stops the build. */
#ifndef SHELL_EXTRA_APPS
#define SHELL_EXTRA_APPS(X)
#endif
#define SHELL_APPS(X)                       \
    X(APP_AI,       "小智", true)          \
    X(APP_SCHEDULE, "日程", true)          \
    X(APP_FOCUS,    "专注", true)           \
    X(APP_MUSIC,    "音乐", true)          \
    X(APP_WEATHER,  "天气", true)          \
    X(APP_SETTINGS, "设置", true)           \
    X(APP_CAMERA,   "相机", true)          \
    X(APP_PHOTOS,   "相册", true)          \
    SHELL_EXTRA_APPS(X)

#define APP_ENTRY(id, name, ready) _Static_assert((id) > 0 && (id) <= SHELL_MAX_APPS, "Invalid app ID");
SHELL_APPS(APP_ENTRY)
#undef APP_ENTRY
#define APP_ENTRY(id, name, ready) id,
static const app_id_t apps[] = { SHELL_APPS(APP_ENTRY) };
#undef APP_ENTRY

const char *shell_name(app_id_t id)
{
    switch (id) {
#define APP_ENTRY(key, name, ready) case key: return name;
        SHELL_APPS(APP_ENTRY)
#undef APP_ENTRY
    default: return "";
    }
}

bool shell_ready(app_id_t id)
{
    switch (id) {
#define APP_ENTRY(key, name, ready) case key: return ready;
        SHELL_APPS(APP_ENTRY)
#undef APP_ENTRY
    default: return false;
    }
}

static uint32_t bit(app_id_t id)
{
    return id > APP_NONE && id <= SHELL_MAX_APPS ? UINT32_C(1) << id : 0;
}

bool shell_installed(const shell_model_t *s, app_id_t id)
{
    return (s->prefs.known_mask & bit(id)) != 0;
}

bool shell_init(shell_model_t *s, const shell_prefs_t *saved)
{
    uint32_t known = 0;
    for (size_t i = 0; i < sizeof(apps); ++i) known |= bit(apps[i]);
    return shell_init_mask(s, saved, known);
}

bool shell_init_mask(shell_model_t *s, const shell_prefs_t *saved, uint32_t known)
{
    known = (known & ~UINT32_C(1)) | bit(APP_SETTINGS);
    shell_prefs_t p = {
        .version = SHELL_PREFS_VERSION, .known_mask = known,
        .landscape = 1, .brightness = 90, .sleep_s = 120,
        .home = { APP_AI, APP_WEATHER, APP_FOCUS, APP_MUSIC, APP_PHOTOS, APP_SETTINGS },
    };
    if (saved && saved->version == SHELL_PREFS_VERSION &&
        (saved->known_mask & bit(APP_SETTINGS))) {
        if (saved->landscape <= 1) p.landscape = saved->landscape;
        if (saved->brightness >= 20 && saved->brightness <= 100) p.brightness = saved->brightness;
        if (saved->sleep_s == 0 || saved->sleep_s == 30 ||
            saved->sleep_s == 120 || saved->sleep_s == 300) p.sleep_s = saved->sleep_s;

        p.new_mask = (saved->new_mask | ~saved->known_mask) & known & ~bit(APP_SETTINGS);
        uint32_t eligible = known & saved->known_mask & ~bit(APP_SETTINGS);
        p.hidden_mask = saved->hidden_mask & eligible;
        eligible &= ~p.hidden_mask;
        for (int i = 0; i < SHELL_HOME_SLOTS - 1; ++i) {
            app_id_t id = saved->home[i];
            p.home[i] = (eligible & bit(id)) ? id : APP_NONE;
            eligible &= ~bit(id);
        }
    }
    for (int i=0;i<SHELL_HOME_SLOTS-1;i++)
        if (!(known & bit(p.home[i]))) p.home[i]=APP_NONE;
    bool changed = !saved || memcmp(&p, saved, sizeof(p)) != 0;
    *s = (shell_model_t){ .prefs = p, .focus_minutes = 25 };
    shell_focus_reset(s);
    return changed;
}

bool shell_hidden(const shell_model_t *s, app_id_t id)
{
    return (s->prefs.hidden_mask & bit(id)) != 0;
}

bool shell_new(const shell_model_t *s, app_id_t id)
{
    return (s->prefs.new_mask & bit(id)) != 0;
}

int shell_list(const shell_model_t *s, app_id_t *out, bool include_hidden)
{
    int n = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (app_id_t id=1; id<=SHELL_MAX_APPS; ++id) {
            if (!shell_installed(s,id)) continue;
            if (shell_new(s, id) != (pass == 0)) continue;
            if (include_hidden || !shell_hidden(s, id)) out[n++] = id;
        }
    }
    return n;
}

int shell_slot(const shell_model_t *s, app_id_t id)
{
    if (id == APP_NONE) return -1;
    for (int i = 0; i < SHELL_HOME_SLOTS; ++i) {
        if (s->prefs.home[i] == id) return i;
    }
    return -1;
}

static void remember_layout(shell_model_t *s)
{
    memcpy(s->undo_home, s->prefs.home, sizeof(s->undo_home));
    s->undo_hidden = s->prefs.hidden_mask;
    s->can_undo = true;
}

bool shell_set_home(shell_model_t *s, const app_id_t home[SHELL_HOME_SLOTS])
{
    if (home[SHELL_HOME_SLOTS-1] != APP_SETTINGS) return false;
    uint32_t allowed = s->prefs.known_mask & ~s->prefs.hidden_mask & ~bit(APP_SETTINGS);
    for (int i = 0; i < SHELL_HOME_SLOTS-1; ++i) {
        if (!home[i]) continue;
        if (!(allowed & bit(home[i]))) return false;
        allowed &= ~bit(home[i]);
    }
    if (!memcmp(home,s->prefs.home,sizeof s->prefs.home)) return false;
    remember_layout(s);
    memcpy(s->prefs.home,home,sizeof s->prefs.home);
    return true;
}

bool shell_migrate_stock(shell_model_t *s)
{
    const app_id_t old[]={APP_AI,APP_SCHEDULE,APP_FOCUS,APP_MUSIC,APP_WEATHER,APP_SETTINGS};
    const app_id_t next[]={APP_AI,APP_WEATHER,APP_FOCUS,APP_MUSIC,APP_PHOTOS,APP_SETTINGS};
    if (memcmp(s->prefs.home,old,sizeof old) || !shell_set_home(s,next)) return false;
    s->can_undo=false;
    return true;
}

bool shell_pin(shell_model_t *s, app_id_t id, int slot)
{
    if (!shell_installed(s, id) || id == APP_SETTINGS || shell_hidden(s, id)) return false;
    int old = shell_slot(s, id);
    if (slot == -1) {
        if (old >= 0) return false;
        for (slot = 0; slot < SHELL_HOME_SLOTS - 1; ++slot) {
            if (s->prefs.home[slot] == APP_NONE) break;
        }
    }
    if (slot < 0 || slot >= SHELL_HOME_SLOTS - 1 || slot == old) return false;
    remember_layout(s);
    if (old >= 0) s->prefs.home[old] = s->prefs.home[slot];
    s->prefs.home[slot] = id;
    return true;
}

bool shell_unpin(shell_model_t *s, app_id_t id)
{
    int slot = shell_slot(s, id);
    if (slot < 0 || id == APP_SETTINGS) return false;
    remember_layout(s);
    s->prefs.home[slot] = APP_NONE;
    return true;
}

bool shell_hide(shell_model_t *s, app_id_t id, bool hide)
{
    if (!shell_installed(s, id) || id == APP_SETTINGS || shell_hidden(s, id) == hide) return false;
    remember_layout(s);
    s->prefs.hidden_mask ^= bit(id);
    int slot = shell_slot(s, id);
    if (hide && slot >= 0) s->prefs.home[slot] = APP_NONE;
    return true;
}

bool shell_undo(shell_model_t *s)
{
    if (!s->can_undo) return false;
    memcpy(s->prefs.home, s->undo_home, sizeof(s->undo_home));
    s->prefs.hidden_mask = s->undo_hidden;
    s->can_undo = false;
    return true;
}

static int task_index(const shell_model_t *s, app_id_t id)
{
    for (int i = 0; i < s->recent_count; ++i) {
        if (s->recent[i] == id) return i;
    }
    return -1;
}

bool shell_open(shell_model_t *s, app_id_t id)
{
    if (!shell_installed(s, id)) return false;
    int index = task_index(s, id);
    if (index < 0) {
        if (shell_hidden(s, id) || s->recent_count >= SHELL_MAX_APPS) return false;
        index = s->recent_count++;
    }
    memmove(s->recent + 1, s->recent, index * sizeof(app_id_t));
    s->recent[0] = id;
    s->prefs.new_mask &= ~bit(id);
    return true;
}

bool shell_close(shell_model_t *s, app_id_t id)
{
    int index = task_index(s, id);
    if (index < 0) return false;
    --s->recent_count;
    memmove(s->recent + index, s->recent + index + 1,
            (s->recent_count - index) * sizeof(app_id_t));
    s->recent[s->recent_count] = APP_NONE;
    if (id == APP_FOCUS) shell_focus_reset(s);
    return true;
}

bool shell_deploy(shell_model_t *s, app_id_t id, bool install)
{
    uint32_t mask=bit(id);
    if (!mask || id==APP_SETTINGS || shell_installed(s,id)==install) return false;
    s->can_undo=false;
    s->prefs.hidden_mask &= ~mask;
    if (install) {
        s->prefs.known_mask |= mask;
        s->prefs.new_mask |= mask;
    } else {
        shell_close(s,id);
        int slot=shell_slot(s,id);
        if (slot>=0) s->prefs.home[slot]=APP_NONE;
        s->prefs.known_mask &= ~mask;
        s->prefs.new_mask &= ~mask;
    }
    return true;
}

void shell_focus_reset(shell_model_t *s)
{
    s->focus_state = FOCUS_IDLE;
    s->deadline_ms = 0;
    s->remaining_ms = s->focus_minutes * 60000;
}

bool shell_focus_select(shell_model_t *s, int minutes)
{
    if (s->focus_state == FOCUS_RUNNING || s->focus_state == FOCUS_PAUSED) return false;
    if (minutes != 15 && minutes != 25 && minutes != 45) return false;
    s->focus_minutes = (uint8_t)minutes;
    shell_focus_reset(s);
    return true;
}

void shell_focus_start(shell_model_t *s, int64_t now_ms)
{
    if (s->focus_state == FOCUS_RUNNING || now_ms < 0 || now_ms > INT64_MAX - 45 * 60000) return;
    if (s->focus_state == FOCUS_DONE) shell_focus_reset(s);
    s->deadline_ms = now_ms + s->remaining_ms;
    s->focus_state = FOCUS_RUNNING;
}

void shell_focus_pause(shell_model_t *s, int64_t now_ms)
{
    if (s->focus_state != FOCUS_RUNNING || now_ms < 0 || now_ms >= s->deadline_ms) return;
    s->remaining_ms = s->deadline_ms - now_ms;
    s->focus_state = FOCUS_PAUSED;
}

bool shell_tick(shell_model_t *s, int64_t now_ms)
{
    if (s->focus_state != FOCUS_RUNNING || now_ms < s->deadline_ms) return false;
    s->focus_state = FOCUS_DONE;
    s->remaining_ms = 0;
    return true;
}

int shell_focus_seconds(const shell_model_t *s, int64_t now_ms)
{
    int64_t ms = s->remaining_ms;
    if (s->focus_state == FOCUS_RUNNING && now_ms >= 0) ms = s->deadline_ms - now_ms;
    return ms <= 0 ? 0 : (int)((ms + 999) / 1000);
}
