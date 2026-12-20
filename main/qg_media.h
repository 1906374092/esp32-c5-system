#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { QG_THUMB_SIZE = 80, QG_THUMBS = 6 };
typedef enum { MEDIA_OFF, MEDIA_CAMERA, MEDIA_GRID, MEDIA_PHOTO, MEDIA_CROP } qg_media_mode_t;
typedef struct {
    uint32_t revision;      // redraw status, item list or wallpaper when this changes
    uint32_t frame;         // new image available, only invalidate the preview
    int count;              // gallery sorted newest first, first photo is index 0
    bool camera_ready, busy, has_wall;
    char message[80];       // Chinese error or last operation; empty when idle
    uint32_t catalog_version; // freeze this together with the index before confirmation
    uint32_t wall_revision;   // changes even when switching between two photo wallpapers
    uint32_t wall_result;     // completed qg_media_submit_wall ticket, 0 before first completion
    bool wall_success;        // result for wall_result, independent of message or busy
} qg_media_state_t;

void qg_media_enable(bool enabled);
void qg_media_init(void);  // call once after board_init, before UI starts
void qg_media_state(qg_media_state_t *out);
// Call on view/selection/rotation changes (not every draw). Grid uses first photo
// index, other views use selected index. Exact target w/h (max 480x320 or 320x480).
// MEDIA_OFF releases camera, never cancels an accepted file save.
void qg_media_view(qg_media_mode_t view, bool landscape, int index, int w, int h);
// Pins the native pixels belonging to the last preview taken by the GUI.
bool qg_media_capture(void);
// UI: freeze index + version when opening the confirmation or crop preview.
// A changed catalog invalidates both actions. Never update a pending selection
// to the new version without asking the user to select the photo again.
bool qg_media_delete_checked(int index, uint32_t version);
// index == -1 restores built-in wallpaper (version ignored). Zero means
// rejected. Freeze the submitted style until state.wall_result == ticket,
// then use state.wall_success, even if another page is already visible.
uint32_t qg_media_submit_wall(int index, uint32_t version);
// Compatibility helpers for callers without deferred UI confirmation.
bool qg_media_delete(int index);         // only after UI confirmation
bool qg_media_apply_wall(int index);     // saves both orientations; no need for SD after
bool qg_media_reset_wall(void);          // restore built-in wallpaper
void qg_media_rescan(void);              // call when SD mount changes
// UI thread only. Descriptor and its pixels stay valid until the next call
// for that slot. Return NULL if not ready. The caller owns no memory.
// Frame is camera/individual photo/crop. Thumbnail slots are 0..5 on the
// current grid page, or slot 0 for the most recent photo in the camera.
const lv_image_dsc_t *qg_media_frame(void);
const lv_image_dsc_t *qg_media_thumb(int slot);
const lv_image_dsc_t *qg_media_wall(bool landscape);

bool qg_media_clear_cache(void);
// Storage task, before unmounting. Wait for accepted writes, close every
// directory/file and reject new SD work until qg_media_rescan().
bool qg_media_quiesce(uint32_t timeout_ms);
#ifdef __cplusplus
}
#endif
