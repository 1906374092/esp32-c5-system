#pragma once
#include "esp_http_server.h"
#include "shell_ui.h"
#include "qg_packages.h"

bool qg_wire_serve(httpd_handle_t hd,const char *ip,bool hotspot);
void qg_wire_stop(void);
bool qg_wire_live(void);
unsigned qg_wire_pin(void);
bool qg_wire_setup_requested(void);
void qg_wire_tick(system_info_t *info,qg_catalog_t *index,bool writable);
bool qg_wire_locked(void);
bool qg_wire_commit(app_id_t id,const qg_package_t *p,bool install);
bool ui_wire_page(void);
void ui_wire_apply(app_id_t id,const qg_package_t *p,bool install);

