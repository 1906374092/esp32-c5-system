#include "shell_model.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const app_id_t initial_home[] = {
    APP_AI, APP_WEATHER, APP_FOCUS, APP_MUSIC, APP_PHOTOS, APP_SETTINGS
};

#ifdef SHELL_EXTRA_APPS
enum { APP_COUNT = 9 };
#else
enum { APP_COUNT = 8 };
#endif

static void test_registry_and_layout(void)
{
    shell_model_t s;
    app_id_t list[SHELL_MAX_APPS];
    assert(shell_init(&s, NULL));
    assert(!s.recent_count && !s.can_undo && !s.prefs.new_mask);
    assert(s.prefs.landscape && s.prefs.brightness == 90 && s.prefs.sleep_s == 120);
    assert(!memcmp(s.prefs.home, initial_home, sizeof(initial_home)));
    assert(shell_list(&s, list, false) == APP_COUNT);
    assert(!strcmp(shell_name(APP_AI), "小智"));
    assert(shell_ready(APP_AI) && shell_ready(APP_FOCUS) && shell_ready(APP_SETTINGS));
    assert(!shell_hide(&s, APP_SETTINGS, true) && !shell_unpin(&s, APP_SETTINGS));
    assert(!shell_pin(&s, APP_CAMERA, 5) && !shell_pin(&s, APP_SETTINGS, 3));
    assert(!shell_pin(&s, APP_CAMERA, -1) && !shell_undo(&s));
    assert(shell_pin(&s, APP_CAMERA, 2));
    assert(shell_slot(&s, APP_CAMERA) == 2 && shell_slot(&s, APP_FOCUS) == -1);
    s.prefs.brightness = 62;
    assert(shell_undo(&s) && !shell_undo(&s) && s.prefs.brightness == 62);
    assert(!memcmp(s.prefs.home, initial_home, sizeof(initial_home)));
    assert(shell_unpin(&s, APP_AI) && shell_unpin(&s, APP_PHOTOS) && shell_pin(&s, APP_PHOTOS, -1));
    assert(shell_slot(&s, APP_PHOTOS) == 0);
    assert(shell_hide(&s, APP_PHOTOS, true));
    assert(shell_hidden(&s, APP_PHOTOS) && shell_slot(&s, APP_PHOTOS) == -1);
    assert(!shell_pin(&s, APP_PHOTOS, -1) && !shell_open(&s, APP_PHOTOS));
    assert(shell_list(&s, list, false) == APP_COUNT - 1);
    assert(shell_list(&s, list, true) == APP_COUNT);
    assert(shell_undo(&s) && shell_slot(&s, APP_PHOTOS) == 0 && !shell_hidden(&s, APP_PHOTOS));
    assert(shell_hide(&s, APP_PHOTOS, true) && shell_hide(&s, APP_PHOTOS, false));
    assert(shell_slot(&s, APP_PHOTOS) == -1);
    assert(!shell_pin(&s, APP_NONE, -1) && !shell_pin(&s, 255, 0));
    assert(!shell_pin(&s, APP_CAMERA, -2) && !shell_open(&s, 32));
    assert(!shell_close(&s, APP_NONE) && !shell_hide(&s, 255, true));
}

static void test_migration(void)
{
    shell_model_t s;
    shell_init(&s, NULL);
    app_id_t old[]={APP_AI,APP_SCHEDULE,APP_FOCUS,APP_MUSIC,APP_WEATHER,APP_SETTINGS};
    memcpy(s.prefs.home,old,sizeof old);
    assert(!shell_init(&s,&s.prefs) && !memcmp(s.prefs.home,old,sizeof old));
    assert(shell_migrate_stock(&s) && !memcmp(s.prefs.home,initial_home,sizeof old));
    assert(!shell_migrate_stock(&s) && !s.can_undo);
    app_id_t edit[]={APP_CAMERA,APP_WEATHER,0,APP_AI,APP_FOCUS,APP_SETTINGS};
    assert(shell_set_home(&s,edit) && !memcmp(s.prefs.home,edit,sizeof edit));
    assert(!shell_migrate_stock(&s));
    edit[1]=APP_CAMERA;
    assert(!shell_set_home(&s,edit) && shell_undo(&s));
    assert(!memcmp(s.prefs.home,initial_home,sizeof edit));
    assert(shell_unpin(&s,APP_PHOTOS));
    assert(shell_pin(&s, APP_CAMERA, 3) && shell_hide(&s, APP_SCHEDULE, true));
    s.prefs.brightness = 20;
    s.prefs.landscape = 0;
    s.prefs.sleep_s = 0;
    shell_prefs_t saved = s.prefs;
    assert(!shell_init(&s, &saved));
    assert(!memcmp(&s.prefs, &saved, sizeof(saved)) && !s.can_undo);
    /* A migrated app goes to the library first, including after another reboot. */
    const app_id_t added = APP_COUNT;
    saved.known_mask &= ~(UINT32_C(1) << added);
    assert(shell_init(&s, &saved));
    assert(!memcmp(saved.home, s.prefs.home, sizeof(saved.home)));
    assert(shell_hidden(&s, APP_SCHEDULE) && shell_new(&s, added));
    app_id_t list[SHELL_MAX_APPS];
    assert(shell_list(&s, list, false) == APP_COUNT - 1 && list[0] == added);
    assert(!shell_init(&s, &s.prefs) && shell_new(&s, added));
    assert(shell_open(&s, added) && !shell_new(&s, added));
    assert(!shell_init(&s, &s.prefs) && !shell_new(&s, added) && !s.recent_count);
    /* Unknown/retired IDs, corrupt values and duplicates cannot enter the UI. */
    saved = s.prefs;
    saved.known_mask |= UINT32_C(1) << 31;
    saved.hidden_mask |= UINT32_C(1) << APP_SETTINGS;
    saved.new_mask |= UINT32_C(1) << 31;
    saved.brightness = 0;
    saved.sleep_s = 17;
    saved.landscape = 255;
    app_id_t invalid[] = { 31, APP_FOCUS, APP_FOCUS, 255, APP_SCHEDULE, APP_AI };
    app_id_t expected[] = { 0, APP_FOCUS, 0, 0, 0, APP_SETTINGS };
    memcpy(saved.home, invalid, sizeof(invalid));
    assert(shell_init(&s, &saved));
    assert(!memcmp(s.prefs.home, expected, sizeof(expected)));
    assert(!shell_new(&s, 31) && !shell_hidden(&s, APP_SETTINGS));
    assert(s.prefs.brightness == 90 && s.prefs.landscape == 1 && s.prefs.sleep_s == 120);
    ++saved.version;
    assert(shell_init(&s, &saved));
    assert(!memcmp(s.prefs.home, initial_home, sizeof(initial_home)));
}

static void test_tasks_and_timer(void)
{
    shell_model_t s;
    shell_init(&s, NULL);
    const int64_t t = INT64_C(8000000000); /* Beyond 32-bit uptime. */
    assert(shell_open(&s, APP_FOCUS));
    assert(!shell_focus_select(&s, 3) && shell_focus_select(&s, 45));
    assert(shell_focus_seconds(&s, t) == 2700 && shell_focus_select(&s, 15));
    shell_focus_start(&s, t);
    shell_focus_start(&s, t + 2000);
    assert(shell_focus_seconds(&s, t + 2001) == 898 && !shell_focus_select(&s, 25));
    assert(shell_open(&s, APP_SETTINGS) && shell_open(&s, APP_AI));
    assert(s.recent_count == 3 && s.recent[2] == APP_FOCUS);
    assert(shell_hide(&s, APP_FOCUS, true) && shell_open(&s, APP_FOCUS));
    assert(s.recent_count == 3 && s.recent[0] == APP_FOCUS && s.recent[1] == APP_AI);
    assert(shell_close(&s, APP_AI) && s.recent_count == 2 && s.recent[1] == APP_SETTINGS);
    s.prefs.landscape = 0;
    shell_focus_pause(&s, t + 10001);
    assert(s.focus_state == FOCUS_PAUSED && shell_focus_seconds(&s, t + 990000) == 890);
    assert(!shell_tick(&s, t + 1000000) && !shell_focus_select(&s, 25));
    shell_focus_start(&s, t + 1000000);
    const int64_t end = t + 1000000 + (900000 - 10001);
    assert(shell_focus_seconds(&s, end - 1) == 1 && !shell_tick(&s, end - 1));
    shell_focus_pause(&s, end);
    assert(shell_tick(&s, end) && !shell_tick(&s, end + 10));
    assert(s.focus_state == FOCUS_DONE && shell_focus_seconds(&s, end) == 0);
    shell_focus_start(&s, end + 1000);
    assert(shell_focus_seconds(&s, end + 1000) == 900);
    assert(shell_close(&s, APP_FOCUS) && !shell_close(&s, APP_FOCUS));
    assert(s.focus_state == FOCUS_IDLE && !shell_tick(&s, end + 1000000));
    assert(shell_hidden(&s, APP_FOCUS) && !shell_open(&s, APP_FOCUS));
    assert(shell_hide(&s, APP_FOCUS, false) && shell_open(&s, APP_FOCUS));
    assert(shell_focus_select(&s, 25));
    shell_focus_start(&s, t);
    assert(shell_tick(&s, t + 10000000));
    shell_focus_reset(&s);
    assert(s.focus_state == FOCUS_IDLE && shell_focus_seconds(&s, t) == 1500);
    shell_focus_start(&s, t);
    assert(!shell_init(&s, &s.prefs));
    assert(!s.recent_count && s.focus_state == FOCUS_IDLE && !shell_tick(&s, t + 10000000));
}

int main(void)
{
    test_registry_and_layout();
    test_migration();
    test_tasks_and_timer();
    printf("PASS: %d apps, layout, NVS migration, recents, focus timer\n", APP_COUNT);
    return 0;
}
