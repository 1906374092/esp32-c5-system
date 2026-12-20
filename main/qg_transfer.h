#pragma once

#include <stdbool.h>
#include "esp_http_server.h"

// The manager authenticates the request and reserves the mounted card for
// the duration of the handler. Check its session on every network chunk.
bool qg_transfer_active(void);
esp_err_t qg_transfer_list(httpd_req_t *r);
esp_err_t qg_transfer_upload(httpd_req_t *r,bool *photo_changed);
esp_err_t qg_transfer_mkdir(httpd_req_t *r);
esp_err_t qg_transfer_download(httpd_req_t *r);
