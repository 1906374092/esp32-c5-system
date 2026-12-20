// Build with sdk/build_app.py --services. Only the two test buttons start I/O.
#include "qg_sdk.h"

enum { REFRESH = 1, NETWORK, STORAGE };
enum { IDLE, HTTP, CHECK, WRITE, READ, DELETE_KEY, CONFIRM, RECOVER };
typedef struct {
    uint32_t session;
    int stage;
    int error;
    char message[90], result[16];
} demo_t;
_Static_assert(sizeof(demo_t) <= QG_STATE_BYTES, "state exceeds host allocation");

static const char url[] =
    "https://api.open-meteo.com/v1/forecast?latitude=52.52&longitude=13.41&current=temperature_2m";
static const char key[] = "demo_probe_v1";
static const char sample[] = "qg-service-demo-v1";

static void status(const qg_sdk_t *a, const char *result, const char *message, int error)
{
    demo_t *d = a->state;
    d->stage = IDLE;
    d->error = error;
    a->format(d->result, sizeof d->result, "%s", result);
    a->format(d->message, sizeof d->message, "%s", message);
}

static void failed(const qg_sdk_t *a, int code)
{
    demo_t *d = a->state;
    const char *why = code == QG_ERR_BUSY ? "服务忙，请稍后再试" :
                      code == QG_ERR_OFFLINE ? "请检查连接后重试" :
                      code == QG_ERR_LIMIT ? "数据过大" :
                      code == QG_ERR_MEMORY ? "可用内存不足" :
                      d->stage == HTTP ? "网络请求失败" : "请检查 TF 卡";
    status(a, d->stage == HTTP ? "HTTP_ERROR" : "TF_ERROR", why, 1);
}

static void submit(const qg_sdk_t *a, int stage, int rc)
{
    demo_t *d = a->state;
    status(a, "BUSY", stage == HTTP ? "正在连接 Open-Meteo" : "正在验证 TF 卡读写", 0);
    d->stage = stage;
    if (rc != QG_OK) failed(a, rc);
}

static int contains(const char *data, uint32_t size, const char *token)
{
    for (uint32_t i=0; data && i<size; ++i) {
        uint32_t j=0;
        while (token[j] && j<size-i && data[i+j]==token[j]) ++j;
        if (!token[j]) return 1;
    }
    return 0;
}

static int matches(const qg_service_event_t *e)
{
    if (!e->data || e->size != sizeof sample - 1) return 0;
    for (uint32_t i=0; i<e->size; ++i) if (e->data[i]!=sample[i]) return 0;
    return 1;
}

static void complete(const qg_sdk_t *a)
{
    const qg_services_t *s = a->services;
    const qg_service_event_t *e = &s->event;
    demo_t *d = a->state;
    if (d->stage == IDLE) return;
    int expected = d->stage == HTTP ? QG_HTTPS_GET : d->stage == WRITE ? QG_PUT :
                   (d->stage == DELETE_KEY || d->stage == RECOVER) ? QG_REMOVE : QG_GET;
    if (e->op != expected) { failed(a, QG_ERR_INVALID); return; }
    if (d->stage == CHECK && e->status == QG_ERR_NOT_FOUND) {
        submit(a, WRITE, s->put(key, sample, sizeof sample - 1));
        return;
    }
    if (d->stage == CONFIRM && e->status == QG_ERR_NOT_FOUND) {
        status(a, "TF_OK", "已写入、回读并删除测试数据", 0);
        return;
    }
    if (e->status != QG_OK) { failed(a, e->status); return; }
    switch (d->stage) {
    case HTTP:
        if (e->http_status != 200 || !contains(e->data, e->size, "\"temperature_2m\"")) {
            failed(a, QG_ERR_HTTP);
        } else {
            status(a, "HTTP_OK", "", 0);
            a->format(d->message, sizeof d->message, "HTTPS 200  ·  已接收 %lu B", (unsigned long)e->size);
        }
        break;
    case CHECK:
        // Never overwrite an existing value. A cancelled write can leave our exact marker.
        if (matches(e)) submit(a, RECOVER, s->remove(key));
        else status(a, "TF_ERROR", "测试键已占用，原数据已保留", 1);
        break;
    case RECOVER: submit(a, CHECK, s->get(key)); break;
    case WRITE: submit(a, READ, s->get(key)); break;
    case READ:
        if (matches(e)) submit(a, DELETE_KEY, s->remove(key));
        else status(a, "TF_ERROR", "回读内容不符，数据已保留", 1);
        break;
    case DELETE_KEY: submit(a, CONFIRM, s->get(key)); break;
    case CONFIRM: status(a, "TF_ERROR", "未能确认删除", 1); break;
    }
}

static void details(const qg_sdk_t *a, const qg_info_t *i)
{
    int land = a->width > a->height, w = a->width - 24;
#ifdef QG_DAYBREAK
    enum { FG=0xF2F6FF, SUB=0xA9B9D5, DEEP=0x1C2940, MINT=0x56DCC4 };
#ifdef QG_COMPACT_HEADER
    // Keep the SoC in the title. Eleven separate primitives for a decorative
    // chip are expensive on the C5's strip-based renderer.
    enum { start=28, mem=218 };
    int col=w/2, y=land?60:69, h=land?109:138;
    a->box(12,y,w,h,17,DEEP);
#else
    int x = land ? 156 : 12, y = land ? 60 : 116, h = land ? 109 : 117;
    int cx = land ? 57 : 76, cy = land ? 76 : 59;
    w = a->width - x - 12;
    // Draw the chip glyph using the existing ABI. No extra image or host API.
    a->box(cx, cy, 50, 50, 14, 0x119F9A);
    for (int k = 18; k <= 30; k += 6) {
        a->box(cx+k, cy+8, 3, 34, 1, FG);
        a->box(cx+8, cy+k, 34, 3, 1, FG);
    }
    a->box(cx+11, cy+11, 28, 28, 6, FG);
    a->box(cx+14, cy+14, 22, 22, 3, 0x119F9A);
    a->box(cx+20, cy+20, 10, 10, 2, FG);
    a->text(land?12:137, land?132:75, land?140:144, 18, land?1:0, FG, "ESP32-C5");
    int col = w / 2, start = x + 16, mem = 241;
    a->box(x, y, w, h, 17, DEEP);
#endif
#else
    enum { FG=0xF5F8FE, SUB=0xB8CCE3, DEEP=0x132C43, MINT=0x78DFCF };
    enum { start=28, mem=218 };
    int col = w / 2, y = land ? 60 : 69, h = land ? 109 : 138;
    a->box(12, y, w, h, 20, DEEP);
#endif
    char text[72];
    a->text(start, y+13, col-24, 14, 0, SUB, "本机时间");
    a->text(start+col, y+13, col-24, 14, 0, SUB, i->charging ? "正在充电" : "电池电量");
    if (i->rtc_valid) a->format(text, sizeof text, "%02d:%02d", i->hour, i->minute);
    else a->format(text, sizeof text, "--:--");
    a->text(start, y+(land?33:42), col-24, 32, 0, FG, text);
    if (i->battery>=0 && i->battery<=100) a->format(text, sizeof text, "%d%%", i->battery);
    else a->format(text, sizeof text, "--");
    a->text(start+col, y+(land?33:42), col-24, 32, 0, MINT, text);
    if (i->wifi && i->rssi<0) a->format(text, sizeof text, "Wi-Fi  %d dBm", i->rssi);
    else a->format(text, sizeof text, "Wi-Fi  %s", i->wifi?"已连接":"未连接");
    a->text(start, y+h-31, col-20, 14, 0, SUB, text);
    if (i->sd) a->format(text, sizeof text, "TF  %lu MiB", (unsigned long)i->sd_free_mib);
    else a->format(text, sizeof text, "TF  未挂载");
    a->text(start+col, y+h-31, col-20, 14, 0, SUB, text);
    if (!land) {
        a->box(12, mem, w, 74, 20, DEEP);
        a->text(28, mem+13, col-20, 14, 0, SUB, "内部可用");
        a->text(28+col, mem+13, col-20, 14, 0, SUB, "PSRAM 可用");
        a->format(text, sizeof text, "%lu KiB", (unsigned long)(i->heap_free/1024));
        a->text(28, mem+36, col-20, 18, 0, FG, text);
        a->format(text, sizeof text, "%lu KiB", (unsigned long)(i->psram_free/1024));
        a->text(28+col, mem+36, col-20, 18, 0, FG, text);
    }
}

void qg_app(const qg_sdk_t *a)
{
    demo_t *d = a->state;
    const qg_services_t *s = a->services;
    int w = a->width, land = w > a->height;
#ifdef QG_DAYBREAK
    enum { FG=0xF2F6FF, MINT=0x94BAFF, INK=0xFFFFFF, BLUE=0x263754, PRIMARY=0x2D64EC };
#else
    enum { FG=0xF5F8FE, MINT=0x78DFCF, INK=0x093034, BLUE=0x203C56, PRIMARY=MINT };
#endif
    a->button(12, 8, 44, 44, 17, -1, BLUE, FG, 24, "‹");
#ifdef QG_COMPACT_HEADER
    a->text(66, 18, w-169, land?18:14, 0, FG, "设备信息 · ESP32-C5");
#else
    a->text(66, 18, 140, 18, 0, FG, "设备信息");
#endif
    if (!s || s->version != QG_SERVICES_VERSION || !s->https_get || !s->get ||
        !s->put || !s->remove) {
        a->text(12, 120, w-24, 18, 1, FG, "请更新系统后重试");
        a->result("UNSUPPORTED");
        return;
    }
    if (!d->result[0] || d->session != s->session) {
        status(a, "READY", "选择一项测试", 0);
        d->session = s->session;
    }
    if (a->action == QG_ACTION_SERVICE) complete(a);
    else if (d->stage == IDLE) {
        if (a->action == REFRESH) {
            if (s->info.heap_free && s->info.psram_free && s->info.landscape == land)
                status(a, "INFO_OK", "设备信息已刷新", 0);
            else status(a, "INFO_ERROR", "无法获取设备信息", 1);
        } else if (a->action == NETWORK) submit(a, HTTP, s->https_get(url));
        else if (a->action == STORAGE) submit(a, CHECK, s->get(key));
    }
    a->button(w-100, 8, 88, 44, 18, REFRESH, BLUE, FG, 18, "刷新");
    details(a, &s->info);
    a->text(12, land?183:321, w-24, 18, 1, d->error?0xFFAD96:MINT, d->message);
    int h=land?52:60, y=a->height-h-9, button=(w-34)/2;
    a->button(12, y, button, h, 19, NETWORK, d->stage?BLUE:PRIMARY, d->stage?FG:INK, 18, "联网测试");
    a->button(22+button, y, button, h, 19, STORAGE, BLUE, FG, 18, "存储测试");
    a->result(d->result);
}
