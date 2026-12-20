#pragma once
#include <stdint.h>

// Append-only numeric actions. IDs 1–3 are retired. The host owns authentication,
// permissions, clipboard contents, pairing, confirmations and transport timing.
enum {
    QGM_BUILD=4,QGM_SHOT,QGM_CLIPS,QGM_FOCUS,QGM_LOCK,QGM_MEDIA,QGM_PREV,
    QGM_PLAY,QGM_NEXT,QGM_MUTE,QGM_LOWER,QGM_LOUDER,QGM_DESKTOP,QGM_MIC,
    QGM_CAMERA,QGM_SHARE,QGM_DND,QGM_JOIN,QGM_MAIL,QGM_NOTES,QGM_SLEEP
};
enum {
    QGM_LOCKED=1,QGM_PLAYING=16,QGM_MIC_ON=32,QGM_CAMERA_ON=64,QGM_SHARING=128,
    QGM_QUIET=256,QGM_MEETING=512,QGM_MUTED=4096,QGM_FOCUSED=8192
};
enum { QGM_CONNECTION=100,QGM_EDIT,QGM_PROFILE=110 };
enum { QGM_OFFLINE=32,QGM_MAC_ICON,QGM_EDIT_ICON,QGM_PAUSE_ICON,QGM_COVER,QGM_RECEIPT };
enum { QG_CONTROL_NEXT=-4,QG_CONTROL_PREV=-5,QG_CONTROL_APP_ID=15 };
#define QG_CONTROL_VERSION 1
typedef struct {
    uint32_t version,flags;
    uint8_t profile,link,pending,keys[8];  // link 0 unavailable, 1 USB, 2 Wi-Fi
    char title[37];
    void (*icon)(int x,int y,int glyph,uint32_t rgb);   // operation ID or QGM_* icon
    void (*tap)(int x,int y,int w,int h,int action);
    void (*volume)(int x,int y,int w);                  // 40 px system slider
    void (*request)(int action);                        // deferred until qg_app returns
} qg_control_t;
