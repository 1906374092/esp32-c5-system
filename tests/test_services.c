// Real filesystem code, deterministic scheduler and HTTPS responses. No device I/O.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define QG_HOST_SERVICES 1
#define DATA_ROOT "QGData"
#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_INTERNAL 4
#define pdPASS 1
#define ESP_OK 0
#define esp_crt_bundle_attach 42
static bool card = true, reject_task;
static int64_t clock_us = 60000000;
static bool board_sd_ready(void) { return card; }
static int64_t esp_timer_get_time(void) { return clock_us; }
static void *heap_caps_calloc(size_t n, size_t len, int caps) {
    assert(caps == (MALLOC_CAP_8BIT|MALLOC_CAP_SPIRAM));
    return calloc(n, len);
}
static size_t heap_caps_get_free_size(int caps) { return caps == MALLOC_CAP_SPIRAM ? 6000000 : 60000; }
static void (*run)(void *);
static void *job;
static int xTaskCreate(void (*fn)(void *), const char *s, int stack, void *arg, int prio, void *handle) {
    (void)s; (void)prio; (void)handle;
    assert(!run && stack >= 4096);
    if (reject_task) return 0;
    run = fn;
    job = arg;
    return pdPASS;
}
static void vTaskDelete(void *arg) { assert(arg == NULL); }
static void complete(void) {
    assert(run);
    run(job);
    run = NULL;
    job = NULL;
}
typedef struct {
    const char *url;
    int crt_bundle_attach, timeout_ms, buffer_size;
    bool disable_auto_redirect;
} esp_http_client_config_t;
typedef struct {
    int status, header, count, index, delta_us;
    bool full, cleaned;
} reply_t;
static reply_t http;
typedef reply_t *esp_http_client_handle_t;
static reply_t *esp_http_client_init(const esp_http_client_config_t *cfg) {
    assert(cfg->disable_auto_redirect && cfg->crt_bundle_attach == esp_crt_bundle_attach);
    assert(!strcmp(cfg->url, "https://example.com/status") && cfg->timeout_ms > 0);
    return &http;
}
static int esp_http_client_open(reply_t *h, int n) { assert(h == &http && !n); return ESP_OK; }
static int esp_http_client_fetch_headers(reply_t *h) { return h->header; }
static int esp_http_client_get_status_code(reply_t *h) { return h->status; }
static int esp_http_client_read(reply_t *h, char *buf, int len) {
    clock_us += h->delta_us;
    if (len > h->count-h->index) len = h->count-h->index;
    memset(buf, 'a', len);
    h->index += len;
    return len;
}
static bool esp_http_client_is_complete_data_received(reply_t *h) { return h->full; }
static void esp_http_client_cleanup(reply_t *h) { h->cleaned = true; }

#include "../main/qg_services.c"

static const qg_services_t *svc;
static system_info_t sys = {.sd_ok = true, .battery = 86, .rtc_valid = true,
    .local = {.tm_year = 126, .tm_mon = 11, .tm_mday = 20}, .sd_free = 100ULL<<20};

static void result(int op, int status) {
    assert(!qg_services_poll());
    complete();
    assert(!qg_services_sd_busy());
    assert(qg_services_poll() && !qg_services_poll());
    assert(svc->event.op == op && svc->event.status == status);
    assert(svc->event.data && svc->event.data[svc->event.size] == 0);
    if (status != QG_OK) assert(svc->event.size == 0);
}
static void request(int status, int header, int len, bool full, int delay, int expected) {
    http = (reply_t){.status=status, .header=header, .count=len, .full=full, .delta_us=delay};
    char url[] = "https://example.com/status";
    assert(svc->https_get(url) == QG_OK && !qg_services_sd_busy());
    url[9] = 'Z';
    result(QG_HTTPS_GET, expected);
    assert(http.cleaned && svc->event.http_status == status);
    if (expected == QG_OK) assert(svc->event.size == (unsigned)len);
    qg_services_finish();
}

int main(void)
{
    qg_services_open(12);
    svc = qg_services_api(&sys, false, -51, true);
    assert(svc->version == 1 && svc->info.year == 2026 && svc->info.month == 12);
    assert(svc->info.sd_free_mib == 100 && svc->info.landscape && svc->info.battery == 86);
    assert(svc->info.uptime_ms == 60000 && svc->info.rssi == 0);
    assert(svc->https_get("https://example.com/status") == QG_ERR_OFFLINE);
    assert(svc->https_get("http://example.com") == QG_ERR_INVALID);
    assert(svc->https_get("https://") == QG_ERR_INVALID);
    assert(svc->https_get("https://example.com/\r\nHost:abc") == QG_ERR_INVALID);
    assert(svc->get("../a") == QG_ERR_INVALID && svc->get("") == QG_ERR_INVALID);
    assert(svc->get("1234567890123456789012345") == QG_ERR_INVALID);
    assert(svc->put("k", "x", 4097) == QG_ERR_LIMIT);
    assert(svc->put("k", NULL, 1) == QG_ERR_INVALID);

    reject_task = true;
    assert(svc->get("a") == QG_ERR_MEMORY && !qg_services_sd_busy());
    reject_task = false;
    assert(svc->get("test_K") == QG_OK && qg_services_sd_busy());
    assert(svc->remove("abc") == QG_ERR_BUSY);
    result(QG_GET, QG_ERR_NOT_FOUND);
    char value[] = {'x', 0, 'z'};
    assert(svc->put("test_K", value, 3) == QG_OK);
    value[0] = 0;
    qg_services_finish();
    result(QG_PUT, QG_OK);
    qg_services_finish();
    assert(svc->get("TEST_K") == QG_OK);
    result(QG_GET, QG_OK);
    assert(svc->event.size == 3 && !memcmp(svc->event.data, "x\0z", 3));
    qg_services_finish();

    // Writes finish even across screens. Old session events must be dropped.
    uint32_t session = svc->session;
    assert(svc->put("test_k", "abc", 3) == QG_OK);
    qg_services_close();
    qg_services_open(12);
    assert(svc->session != session);
    complete();
    assert(!qg_services_poll() && !qg_services_sd_busy());
    qg_services_close();
    qg_services_open(13);
    assert(svc->get("test_k") == QG_OK);
    result(QG_GET, QG_ERR_NOT_FOUND);
    qg_services_finish();
    qg_services_close();
    qg_services_open(12);
    assert(!rename("QGData/12/v_test_k.dat", "QGData/12/v_test_k.bak"));
    assert(svc->get("test_k") == QG_OK);
    result(QG_GET, QG_OK);
    assert(!strcmp(svc->event.data, "abc"));
    qg_services_finish();
    assert(svc->remove("test_k") == QG_OK);
    result(QG_REMOVE, QG_OK);
    qg_services_finish();
    assert(svc->get("test_k") == QG_OK);
    result(QG_GET, QG_ERR_NOT_FOUND);
    qg_services_finish();
    card = false;
    svc = qg_services_api(&sys, true, -43, false);
    assert(!svc->info.sd && svc->info.rssi == -43);
    assert(svc->put("test_k", "", 0) == QG_ERR_OFFLINE);

    request(200, 2, 2, true, 0, QG_OK);
    request(200, 0, 4096, true, 0, QG_OK);
    request(200, 4097, 0, false, 0, QG_ERR_LIMIT);
    request(200, 0, 4097, true, 0, QG_ERR_LIMIT);
    request(200, 8, 6, false, 0, QG_ERR_IO);
    request(200, 1000, 1000, true, 7000000, QG_ERR_IO);
    request(301, 40, 40, true, 0, QG_ERR_HTTP);
    request(404, 40, 40, true, 0, QG_ERR_HTTP);
    qg_services_close();
    assert(svc->get("test_k") == QG_ERR_INVALID);
    puts("PASS: system snapshot, storage recovery/isolation, request lifetime, HTTPS limits and failures");
}
