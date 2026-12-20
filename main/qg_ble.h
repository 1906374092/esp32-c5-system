#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { QG_PEERS=12 };
typedef struct {
    char name[48], addr[18];
    int rssi;
    bool bonded, linked;
} qg_peer_t;
typedef struct {
    uint32_t revision;
    bool enabled, scanning, connecting, confirm;
    unsigned notifications;
    char status[80];
    int count;
    qg_peer_t peers[QG_PEERS];
} qg_ble_state_t;
typedef enum { BT_ON, BT_OFF, BT_SEARCH, BT_CANCEL, BT_LINK, BT_DROP,
               BT_FORGET, BT_ACCEPT, BT_REJECT } qg_ble_cmd_t;
void qg_ble_init(void);
bool qg_ble_snapshot(qg_ble_state_t *out);
// BT_ACCEPT applies only to the linked row and the last displayed comparison
// code. BT_REJECT also works when leaving the details page without its index.
bool qg_ble_request(qg_ble_cmd_t cmd,int index);
