#pragma once
#include <stdint.h>
#define QG_UNKNOWN UINT32_MAX
#define QG_ACTION_PULSE (-3)
enum { QG_SPEED_CHART=1,QG_CPU_CHART,QG_CPU_DIAL,QG_QUOTA_RING,QG_TOKEN_ICON,
       QG_MAC_ICON,QG_CODEX_ICON,QG_RAM_ICON,QG_NET_ICON,QG_DISK_ICON };
typedef struct {
    uint32_t id, state, elapsed_s, speed_x10, output_tokens, stamp, speed_kind;
} qg_task_t;
typedef struct {
    uint32_t remaining, minutes, reset;
} qg_quota_t;
typedef struct {
    // Unknown numeric values are QG_UNKNOWN. flags: awake, locked, system, events, quota.
    uint32_t flags, cpu, user, system, mem_used_mib, mem_total_mib, pressure, swap_mib;
    uint32_t down_kib_s,up_kib_s,disk_free_gib,disk_total_gib,battery,ac,thermal;
    qg_quota_t quota[2];
    qg_task_t task[3];
    uint32_t interval_ms[3];
} qg_sample_t;
typedef struct {
    qg_sample_t data;
    uint32_t paired, link, age_s, wifi_enabled; // link: 0 offline, 1 USB, 2 LAN
    char ipv4[16];
    uint32_t speed_mean_x10, speed_peak_x10, speed_count;
    int32_t tz_minutes;
    uint32_t unix_s;
    // Signature and allocations belong to host. No callbacks persist beyond qg_app.
    void (*chart)(int x,int y,int w,int h,int kind,int value,uint32_t color);
    void (*tap)(int x,int y,int w,int h,int action);
    void (*settings)(void);
} qg_pulse_t;
