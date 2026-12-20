#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "qg_sdk.h"

typedef struct {
    uint32_t version;
    char name[20], description[52];
    uint8_t digest[32];  // SHA-256 of header and ELF, bound to the installed version
} qg_native_info_t;

typedef struct {
    uint32_t read_us, verify_us, relocate_us;
} qg_native_timing_t;

// Probe has no side effects on the active app. Serialize load, call and
// unload via the shell's storage request / reply queue. One foreground app.
bool qg_native_probe(const char *path, uint8_t id, qg_native_info_t *out);
bool qg_native_load(const char *path, uint8_t id, const uint8_t digest[32]);
bool qg_native_call(const qg_sdk_t *api);
bool qg_native_pulse(void);
bool qg_native_control(void);
void qg_native_unload(void);
uint32_t qg_native_span(void);
qg_native_timing_t qg_native_timing(void); // last successful launch
