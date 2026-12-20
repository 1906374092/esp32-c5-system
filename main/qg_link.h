#pragma once
#include "qg_pulse.h"
#include <stdbool.h>

// Driver owns all secrets and transport state. Only the UI consumes samples.
void qg_link_init(void);
void qg_link_page(uint8_t app, const char *ip);
bool qg_link_pending(void);
bool qg_link_paired(void);
bool qg_link_wifi(void);
enum { LINK_APPROVE=1, LINK_CANCEL, LINK_TOGGLE, LINK_FORGET };
void qg_link_action(int action);
bool qg_link_fetch(qg_sample_t *sample, uint8_t *link);
void qg_link_finish(bool displayed);

// QGX1. Commands are fixed numeric actions, never arbitrary strings.
enum {
    // IDs 1-3 are retired. Never reuse a command sent by older firmware.
    QG_CMD_BUILD=4, QG_CMD_SHOT,
    QG_CMD_BOARD, QG_CMD_FOCUS, QG_CMD_LOCK, QG_CMD_MEDIA, QG_CMD_PREV,
    QG_CMD_PLAY, QG_CMD_NEXT, QG_CMD_MUTE, QG_CMD_LOWER, QG_CMD_LOUDER,
    QG_CMD_SHOW, QG_CMD_MIC, QG_CMD_CAM, QG_CMD_SHARE, QG_CMD_DND, QG_CMD_JOIN,
    QG_CMD_MAIL, QG_CMD_NOTES, QG_CMD_SLEEP, QG_CMD_VOLUME, QG_CMD_CLIP,
    QG_CMD_SEEK, QG_CMD_PIN, QG_CMD_CLEAR, QG_CMD_PROBE, QG_CMD_PING
};
static inline bool qg_shortcut(int id){return id>=QG_CMD_BUILD && id<=QG_CMD_SLEEP;}
enum {
    QG_LOCKED=1, QG_CONTROL=2, QG_CLIPS=4, QG_NOTIFY=8, QG_PLAYING=16,
    QG_MIC=32, QG_CAM=64, QG_SHARE=128, QG_DND=256, QG_MEETING=512,
    QG_FOLLOW=1024, QG_MUTED=4096, QG_FOCUSED=8192
};
enum {
    QG_ACK_OK, QG_ACK_DISABLED, QG_ACK_LOCKED, QG_ACK_UNAVAILABLE,
    QG_ACK_FAILED, QG_ACK_TIMEOUT
};
typedef struct {
    uint32_t flags,revision,pos,dur,ack_seq,ack_us,notice_seq;
    uint8_t deck[3][8],profile,volume,link,ack_status,ack_id;
    char title[37],artist[25],notice[49],clip[3][25];
} qg_link_state_t;
// A stale/disconnected snapshot is zeroed. Volume 255 means unavailable.
bool qg_link_state(qg_link_state_t *out);
// Zero means unavailable/busy. Match the returned sequence with ack_seq.
// VOLUME: 0..100, SEEK: seconds, CLIP/PIN: 0..2, all other arguments zero.
uint32_t qg_link_send(uint8_t id,uint32_t arg);
#ifdef QG_PULSE_TEST
int qg_link_test_cmd(void);
void qg_link_test_tick(void);
#endif
