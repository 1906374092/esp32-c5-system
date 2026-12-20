// UI owns pending/delivering. Workers use a private copy and never access
// app memory, calling code or LVGL widgets.
#include "qg_services.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef ESP_PLATFORM
#include "board.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define DATA_ROOT "/sdcard/QGData"
#endif

typedef struct {
    uint32_t session;
    uint8_t app;
    bool done;
    qg_service_event_t event;
    char arg[QG_SERVICE_URL_MAX + 1];
    char bytes[QG_SERVICE_MAX_BYTES + 1];
} request_t;

static request_t *pending, *delivering;
static uint8_t owner;
static bool sd_busy;
static qg_services_t api;

static bool key_valid(const char *key)
{
    if (!key || !*key) return false;
    for (unsigned i = 0; key[i]; ++i) {
        char c = key[i];
        if (i >= QG_SERVICE_KEY_MAX || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                       (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

static bool url_valid(const char *url)
{
    if (!url || strncmp(url, "https://", 8)) return false;
    size_t n = strnlen(url, QG_SERVICE_URL_MAX + 1);
    if (n <= 8 || n > QG_SERVICE_URL_MAX || strcspn(url + 8, "/:?#") == 0) return false;
    for (size_t i = 8; i < n; ++i) {
        unsigned char c = url[i];
        if (c <= 32 || c >= 127 || c == '\\' || c == '#' || c == '@') return false;
    }
    return true;
}

static int fetch(request_t *r)
{
    esp_http_client_config_t cfg = {
        .url = r->arg, .crt_bundle_attach = esp_crt_bundle_attach,
        .disable_auto_redirect = true, .timeout_ms = 6000, .buffer_size = 1024,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) return QG_ERR_IO;
    int result = QG_ERR_IO;
    int64_t until = esp_timer_get_time() + 12000000;
    if (esp_http_client_open(h, 0) != ESP_OK) goto out;
    int64_t length = esp_http_client_fetch_headers(h);
    if (length < 0) goto out;
    int status = r->event.http_status = esp_http_client_get_status_code(h);
    if (status < 200 || status >= 300) { result = QG_ERR_HTTP; goto out; }
    if (length > QG_SERVICE_MAX_BYTES) { result = QG_ERR_LIMIT; goto out; }
    // A one-byte lookahead distinguishes a full chunked response from truncation.
    unsigned total = 0;
    while (esp_timer_get_time() < until) {
        unsigned want = sizeof r->bytes - total;
        int n = esp_http_client_read(h, r->bytes + total, want > 512 ? 512 : (int)want);
        if (n < 0) break;
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(h) && (!length || total == length)) {
                r->event.size = total;
                result = QG_OK;
            }
            break;
        }
        total += n;
        if (total > QG_SERVICE_MAX_BYTES) { result = QG_ERR_LIMIT; break; }
    }
out:
    esp_http_client_cleanup(h);
    return result;
}

static bool remove_if_present(const char *file)
{
    return !unlink(file) || errno == ENOENT;
}

static int storage(request_t *r)
{
    if (!board_sd_ready()) return QG_ERR_OFFLINE;
    char dir[sizeof DATA_ROOT + 5], path[sizeof DATA_ROOT + QG_SERVICE_KEY_MAX + 18];
    char tmp[sizeof path], backup[sizeof path];
    snprintf(dir, sizeof dir, DATA_ROOT "/%02u", r->app);
    char key[QG_SERVICE_KEY_MAX + 1];
    for (size_t i = 0; ; ++i) {
        char c = r->arg[i];
        key[i] = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
        if (!c) break;
    }
    snprintf(path, sizeof path, "%s/v_%s.dat", dir, key);
    snprintf(tmp, sizeof tmp, "%s/v_%s.new", dir, key);
    snprintf(backup, sizeof backup, "%s/v_%s.bak", dir, key);
    struct stat st;
    if (stat(path, &st)) {
        if (errno != ENOENT) return QG_ERR_IO;
        // FAT doesn't support replace-on-rename. Restore a previous committed
        // value if the device lost power between the two rename operations.
        if (rename(backup, path) && errno != ENOENT) return QG_ERR_IO;
    } else if (!remove_if_present(backup)) return QG_ERR_IO;
    if (r->event.op == QG_REMOVE) {
        if (!remove_if_present(tmp)) return QG_ERR_IO;
        if (!unlink(path)) return QG_OK;
        return errno == ENOENT ? QG_ERR_NOT_FOUND : QG_ERR_IO;
    }
    if (r->event.op == QG_GET) {
        FILE *f = fopen(path, "rb");
        if (!f) return errno == ENOENT ? QG_ERR_NOT_FOUND : QG_ERR_IO;
        size_t n = fread(r->bytes, 1, sizeof r->bytes, f);
        bool ok = !ferror(f);
        if (fclose(f) || !ok) return QG_ERR_IO;
        if (n > QG_SERVICE_MAX_BYTES) return QG_ERR_LIMIT;
        r->event.size = n;
        return QG_OK;
    }
    if ((mkdir(DATA_ROOT, 0775) && errno != EEXIST) ||
        (mkdir(dir, 0775) && errno != EEXIST) || !remove_if_present(tmp)) return QG_ERR_IO;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return QG_ERR_IO;
    size_t size = r->event.size;
    bool ok = write(fd, r->bytes, size) == (ssize_t)size && !fsync(fd);
    if (close(fd) || !ok) { unlink(tmp); return QG_ERR_IO; }
    bool old = !rename(path, backup);
    if ((!old && errno != ENOENT) || rename(tmp, path)) {
        if (old) rename(backup, path);
        unlink(tmp);
        return QG_ERR_IO;
    }
    if (old) unlink(backup);
    return QG_OK;
}

static void service_task(void *arg)
{
    request_t *r = arg;
    bool sd = r->event.op != QG_HTTPS_GET;
    r->event.status = sd ? storage(r) : fetch(r);
    if (r->event.status != QG_OK || r->event.op == QG_PUT) r->event.size = 0;
    r->bytes[r->event.size] = 0;
    r->event.data = r->bytes;
    if (sd) __atomic_store_n(&sd_busy, false, __ATOMIC_RELEASE);
    __atomic_store_n(&r->done, true, __ATOMIC_RELEASE);
    vTaskDelete(NULL);
}

static int submit(int op, const char *arg, const void *bytes, uint32_t size)
{
    bool sd = op != QG_HTTPS_GET;
    if (!owner || (sd ? !key_valid(arg) : !url_valid(arg)) || (size && !bytes))
        return QG_ERR_INVALID;
    if (size > QG_SERVICE_MAX_BYTES) return QG_ERR_LIMIT;
    if (pending) return QG_ERR_BUSY;
    if (sd ? !api.info.sd : !api.info.wifi) return QG_ERR_OFFLINE;

    request_t *r = heap_caps_calloc(1, sizeof *r, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!r) return QG_ERR_MEMORY;
    r->app = owner;
    r->session = api.session;
    r->event.op = op;
    r->event.size = size;
    strcpy(r->arg, arg);
    if (size) memcpy(r->bytes, bytes, size);
    pending = r;
    if (sd) __atomic_store_n(&sd_busy, true, __ATOMIC_RELEASE);
    if (xTaskCreate(service_task, "qg_service", sd ? 5120 : 8192, r, 2, NULL) != pdPASS) {
        if (sd) __atomic_store_n(&sd_busy, false, __ATOMIC_RELEASE);
        pending = NULL;
        free(r);
        return QG_ERR_MEMORY;
    }
    return QG_OK;
}

static int https_get(const char *url) { return submit(QG_HTTPS_GET, url, NULL, 0); }
static int put(const char *key, const void *bytes, uint32_t size) { return submit(QG_PUT, key, bytes, size); }
static int get(const char *key) { return submit(QG_GET, key, NULL, 0); }
static int erase(const char *key) { return submit(QG_REMOVE, key, NULL, 0); }

void qg_services_open(uint8_t id)
{
    owner = id >= 10 && id <= SHELL_MAX_APPS ? id : 0;
    ++api.session;
    api.version = QG_SERVICES_VERSION;
    api.https_get = https_get;
    api.put = put;
    api.get = get;
    api.remove = erase;
}

void qg_services_close(void)
{
    // Accepted writes complete even on a switch to another app. The session
    // comparison prevents publishing old data to another foreground instance.
    owner = 0;
}

bool qg_services_poll(void)
{
    if (delivering || !pending || !__atomic_load_n(&pending->done, __ATOMIC_ACQUIRE)) return false;
    request_t *r = pending;
    pending = NULL;
    if (!owner || owner != r->app || api.session != r->session) {
        free(r);
        return false;
    }
    delivering = r;
    api.event = r->event;
    return true;
}

void qg_services_finish(void)
{
    api.event = (qg_service_event_t){0};
    free(delivering);
    delivering = NULL;
}

bool qg_services_sd_busy(void)
{
    return __atomic_load_n(&sd_busy, __ATOMIC_ACQUIRE);
}

const qg_services_t *qg_services_api(const system_info_t *sys, bool wifi, int rssi, bool landscape)
{
    const struct tm *t = &sys->local;
    api.info = (qg_info_t){
        .year = t->tm_year + 1900, .month = t->tm_mon + 1, .day = t->tm_mday,
        .hour = t->tm_hour, .minute = t->tm_min, .second = t->tm_sec,
        .rtc_valid = sys->rtc_valid, .battery = sys->battery, .charging = sys->charging,
        .wifi = wifi, .rssi = wifi ? rssi : 0, .sd = sys->sd_ok && board_sd_ready(),
        .landscape = landscape, .uptime_ms = (uint32_t)(esp_timer_get_time() / 1000),
        .heap_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        .psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        .sd_free_mib = sys->sd_ok ? (uint32_t)(sys->sd_free >> 20) : 0,
    };
    return &api;
}
