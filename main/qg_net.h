#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { QG_WIFI_MAX = 10, QG_EVENTS_MAX = 16, QG_HOURS = 8 };
typedef struct {
    uint32_t id;
    char date[11], time[6], title[97];  // YYYY-MM-DD, HH:MM, UTF-8
    bool done;
} qg_event_t;
typedef struct {
    bool valid, cached, busy;
    char city[65], updated[17], condition[20], error[64];
    int current;
    struct { char time[6], condition[20]; int temp; } hourly[QG_HOURS];
    struct { char date[6], condition[20]; int low, high; } daily[3];
} qg_weather_t;
typedef enum {
    QG_SETUP_READY, QG_SETUP_CONNECTING, QG_SETUP_FAILED, QG_SETUP_CONNECTED, QG_SETUP_UNSAVED
} qg_setup_phase_t;
typedef enum {
    QG_WIFI_OPEN, QG_WIFI_PERSONAL, QG_WIFI_ENTERPRISE, QG_WIFI_UNSUPPORTED
} qg_wifi_security_t;
typedef struct {
    char ssid[33];
    int rssi;
    uint8_t channel;
    qg_wifi_security_t security;
} qg_wifi_network_t;
typedef struct {
    uint32_t revision;
    bool phone_joined,wireless;
    uint32_t pair_code;
    qg_setup_phase_t phase;
    bool enabled, connected, connecting, scanning, configured, portal, synced;
    int rssi, scan_count, event_count;
    char ssid[33], ip[16], error[80], ap_ssid[24], ap_key[17];
    qg_wifi_network_t scan[QG_WIFI_MAX];
    qg_event_t events[QG_EVENTS_MAX]; // Only today's items, sorted by time.
    qg_weather_t weather;
} qg_net_state_t;

// Call once after qg_prefs and the board are initialized. All operations are asynchronous.
void qg_net_init(void);
// Snapshot into static/heap memory, not a small task stack. Returns true when changed.
bool qg_net_snapshot(qg_net_state_t *out);
void qg_wifi_enable(bool on);
void qg_wifi_scan(void);
void qg_wifi_reconnect(void);
void qg_wifi_forget(void);
void qg_wireless(bool open);
void qg_portal(bool open); // WPA2 AP, http://192.168.4.1/ . Automatically expires in 10 min.
void qg_event_toggle(uint32_t id);
void qg_weather_refresh(void);
void qg_weather_enable(bool enabled);
#ifdef __cplusplus
}
#endif
