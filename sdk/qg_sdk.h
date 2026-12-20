#pragma once
#include <stdint.h>
#include <stddef.h>
#include "qg_control.h"
#if defined(QG_REQUIRE_PULSE) || defined(QG_HOST_PULSE) || defined(QG_REQUIRE_CONTROL)
#include "qg_pulse.h"
#endif

// ABI 1, ESP32-C5 RV32IMAC/ILP32. All callbacks are synchronous and valid
// only during qg_app(). State contains values, never code or object pointers.
#define QG_ABI 1
#define QG_STATE_BYTES 512
#if defined(QG_REQUIRE_SERVICES) || defined(QG_HOST_SERVICES) || defined(QG_REQUIRE_CONTROL)
// The signed package's services flag prevents older hosts from calling this ABI.
#define QG_SERVICES_VERSION 1
#define QG_ACTION_SERVICE (-2)
#define QG_SERVICE_MAX_BYTES 4096
#define QG_SERVICE_KEY_MAX 24
#define QG_SERVICE_URL_MAX 255
enum {
    QG_OK = 0, QG_ERR_BUSY = -1, QG_ERR_INVALID = -2, QG_ERR_OFFLINE = -3,
    QG_ERR_IO = -4, QG_ERR_NOT_FOUND = -5, QG_ERR_LIMIT = -6,
    QG_ERR_MEMORY = -7, QG_ERR_HTTP = -8
};
enum { QG_HTTPS_GET = 1, QG_PUT, QG_GET, QG_REMOVE };
typedef struct {
    int32_t year, month, day, hour, minute, second, rtc_valid;
    int32_t battery, charging, wifi, rssi, sd, landscape;
    uint32_t uptime_ms, heap_free, psram_free, sd_free_mib;
} qg_info_t;
typedef struct {
    int32_t op, status, http_status;
    uint32_t size;
    const char *data;  // size bytes plus a trailing zero, valid only during this event
} qg_service_event_t;
typedef struct {
    uint32_t version;
    qg_info_t info;
    qg_service_event_t event;
    // QG_OK means accepted. Completion arrives as QG_ACTION_SERVICE while foregrounded.
    // One request at a time. Keys match [A-Za-z0-9_]{1,24} and ignore ASCII case.
    int (*https_get)(const char *url);
    int (*put)(const char *key,const void *data,uint32_t size);
    int (*get)(const char *key);
    int (*remove)(const char *key);
    uint32_t session; // changes on every foreground launch, including a resume
} qg_services_t;
#endif
typedef struct {
    uint32_t abi;
    int32_t width, height, action;   // 0 render, positive button ID, -1 system back
    void *state;
    void (*box)(int x,int y,int w,int h,int radius,uint32_t rgb);
    void (*text)(int x,int y,int width,int font_px,int align,uint32_t rgb,const char *s);
    void (*button)(int x,int y,int w,int h,int radius,int action,uint32_t bg,
                   uint32_t fg,int font_px,const char *s);
    int (*format)(char *dst,size_t n,const char *fmt,...);
    void (*result)(const char *value);
#if defined(QG_REQUIRE_SERVICES) || defined(QG_HOST_SERVICES) || defined(QG_REQUIRE_CONTROL)
    const qg_services_t *services;
#endif
#if defined(QG_REQUIRE_PULSE) || defined(QG_HOST_PULSE) || defined(QG_REQUIRE_CONTROL)
    const qg_pulse_t *pulse;
#endif
#if defined(QG_REQUIRE_CONTROL) || defined(QG_HOST_PULSE) || defined(QG_CONTROL_PREVIEW)
    const qg_control_t *control;
#endif
} qg_sdk_t;
#ifdef __cplusplus
extern "C" {
#endif
void qg_app(const qg_sdk_t *api);
#ifdef __cplusplus
}
#endif
