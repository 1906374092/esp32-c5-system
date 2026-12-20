#pragma once

#include "qg_sdk.h"
#include "shell_ui.h"

// UI thread only except for sd_busy. Never retain an address in app memory.
void qg_services_open(uint8_t id);
void qg_services_close(void);
const qg_services_t *qg_services_api(const system_info_t *sys, bool wifi, int rssi, bool landscape);
bool qg_services_poll(void);
void qg_services_finish(void);
bool qg_services_sd_busy(void);
