/* Headless host adapter for the unmodified device UI and monotonic clock. */
#include "lvgl.h"
#include "shell_ui.h"
#include "qg_packages.h"
#include "qg_native.h"
#include "qg_audio.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

void qg_preview_init(system_info_t *info);
void qg_preview_tick(system_info_t *info);

static lv_display_t *display;
static uint16_t pixels[480 * 320], draw_a[480 * 32], draw_b[480 * 32];
static shell_model_t model;
static system_info_t info = {
    .rtc_valid = true, .sd_checked = true, .sd_ok = true, .sd_tested = true,
    .sd_free = UINT64_C(127832915968), .sd_total = UINT64_C(127832948736),
    .battery = 83,
};
static int64_t now_ms;
static int brightness = 90;

static int width(void) { return lv_display_get_horizontal_resolution(display); }
static int height(void) { return lv_display_get_vertical_resolution(display); }

static bool rotate(bool landscape)
{
    lv_display_set_resolution(display, landscape ? 480 : 320, landscape ? 320 : 480);
    return true;
}

static void backlight(uint8_t value) { brightness = value; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *src)
{
    assert(a->x1 >= 0 && a->x2 < width() && a->y1 >= 0 && a->y2 < height());
    ui_capture(a->x1,a->y1,a->x2-a->x1+1,a->y2-a->y1+1,(uint16_t*)src);
    size_t bytes = (size_t)(a->x2 - a->x1 + 1) * 2;
    for (int y = a->y1; y <= a->y2; ++y) {
        memcpy(&pixels[y * width() + a->x1], src, bytes);
        src += bytes;
    }
    lv_display_flush_ready(d);
}

static bool paint(int x,int y,int w,int h,ui_scanline_t fill)
{
    lv_refr_now(display);
    assert(x>=0 && y>=0 && x+w<=width() && y+h<=height());
    for(int i=0;i<h;i++)fill(pixels+(y+i)*width()+x,x,y+i,w);
    return true;
}
static app_id_t preview_launch;
static bool mock_loaded;
static app_id_t loaded_id;
void qg_control_app(const qg_sdk_t *api);
bool qg_launch_request(app_id_t id){preview_launch=id;return info.sd_ok;}
bool qg_native_call(const qg_sdk_t *api){
    assert(mock_loaded);
    if(loaded_id==APP_MAC_CONTROL)qg_control_app(api);
    else qg_app(api);
    return true;
}
void qg_native_unload(void){mock_loaded=false;}
const char *ui_native_value(void);
static void preview_catalog(void)
{
    qg_catalog_defaults(&qg_available,true);
    if(getenv("QG_CONTROL_MOCK")){
        qg_package_t app={.abi=1,.id=APP_MAC_CONTROL,.route=QG_NATIVE_ROUTE,.name="Mac 控制",.description="常用、影音和会议快捷操作"};
        app.native.digest[0]=app.native.version[0]=1;
        qg_available.item[APP_MAC_CONTROL]=app;qg_available.mask|=QG_APP_BIT(APP_MAC_CONTROL);
    }
    if(getenv("QG_NATIVE_PREVIEW")){
        qg_package_t app={.abi=1,.id=11,.route=QG_NATIVE_ROUTE,.name="计算器",.description="四则运算与百分比"};
        app.native.digest[0]=app.native.version[0]=1;
        qg_available.item[11]=app;qg_available.mask|=QG_APP_BIT(11);
    }
}
static bool store_pending, store_install;
static app_id_t store_id;
bool qg_market_request(app_id_t id,bool install)
{
    if(store_pending || !info.sd_ok || id==APP_SETTINGS)return false;
    store_id=id;store_install=install;store_pending=true;
    return true;
}
void qg_weather_enable(bool enabled){(void)enabled;}
void qg_media_enable(bool enabled){(void)enabled;}
static void update(void)
{
    /* Fixed UTC fixture, independent of the host timezone. */
    time_t t = 1797673260 + now_ms / 1000;
    info.local = *gmtime(&t);
    bool was_mounted=info.sd_ok;
    qg_preview_tick(&info);
    if(info.sd_ok!=was_mounted){
        if(info.sd_ok)preview_catalog();
        else memset(&qg_available,0,sizeof qg_available);
    }
    if(preview_launch){
        mock_loaded=!getenv("QG_LAUNCH_FAIL");
        loaded_id=preview_launch;
        ui_launch_result(preview_launch,mock_loaded);preview_launch=0;
    }
    if(store_pending){store_pending=false;ui_market_result(store_id,store_install,true);}
    ui_update(&info, now_ms);
    lv_timer_handler();
    ui_render_idle();
}

static void advance(int ms, bool down, int x1, int y1, int x2, int y2)
{
    assert(ms >= 0 && ms <= 3600000);
    for (int elapsed = 0; elapsed < ms;) {
        int dt = ms - elapsed > 16 ? 16 : ms - elapsed;
        elapsed += dt;
        now_ms += dt;
        lv_tick_inc((uint32_t)dt);
        if (down) {
            ui_pointer(true, x1 + (x2 - x1) * elapsed / ms,
                       y1 + (y2 - y1) * elapsed / ms, now_ms);
        }
        update();
    }
}

static void wait_ms(int ms) { advance(ms, false, 0, 0, 0, 0); }

static void gesture(int x, int y, int end_x, int end_y, int ms)
{
    assert(x >= 0 && x < width() && y >= 0 && y < height());
    assert(end_x >= 0 && end_x < width() && end_y >= 0 && end_y < height());
    ui_pointer(true, x, y, now_ms);
    advance(ms, true, x, y, end_x, end_y);
    ui_pointer(false, end_x, end_y, now_ms);
    wait_ms(128);
}

static void be32(uint8_t *p, uint32_t v)
{
    for (int i = 3; i >= 0; --i) { p[i] = (uint8_t)v; v >>= 8; }
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t length)
{
    uint8_t value[4];
    be32(value, length);
    fwrite(value, 1, 4, f);
    fwrite(type, 1, 4, f);
    uLong crc = crc32(0, (const uint8_t *)type, 4);
    if (length) {
        fwrite(data, 1, length, f);
        crc = crc32(crc, data, length);
    }
    be32(value, (uint32_t)crc);
    fwrite(value, 1, 4, f);
}

static void save_png(const char *path)
{
    lv_refr_now(display);
    const int w = width(), h = height();
    /* Each PNG row starts with a zero filter byte. */
    uint8_t raw[480 * 320 * 3 + 480];
    size_t used = 0;
    for (int y = 0; y < h; ++y) {
        raw[used++] = 0;
        for (int x = 0; x < w; ++x) {
            uint16_t c = brightness ? pixels[y * w + x] : 0;
            raw[used++] = ((c >> 11) * 255 + 15) / 31;
            raw[used++] = (((c >> 5) & 63) * 255 + 31) / 63;
            raw[used++] = ((c & 31) * 255 + 15) / 31;
        }
    }
    uLongf size = compressBound(used);
    uint8_t *data = malloc(size);
    if (!data || compress2(data, &size, raw, used, 3) != Z_OK) exit(1);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite("\211PNG\r\n\032\n", 1, 8, f);
    uint8_t ihdr[13] = {0};
    be32(ihdr, (uint32_t)w);
    be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;
    ihdr[9] = 2;
    chunk(f, "IHDR", ihdr, sizeof(ihdr));
    chunk(f, "IDAT", data, (uint32_t)size);
    chunk(f, "IEND", NULL, 0);
    free(data);
    if (ferror(f) || fclose(f)) { perror(path); exit(1); }
}

static void report(const char *action)
{
    printf("%" PRId64 " ms  %s  %dx%d  light=%d  tasks=%u  focus=%d  %s\n",
           now_ms, ui_page(), width(), height(), brightness,
           model.recent_count, shell_focus_seconds(&model, now_ms), action);
}

int main(int argc, char **argv)
{
    qg_catalog_defaults(&qg_installed,false);
    preview_catalog();
    if(getenv("QG_NATIVE_PREVIEW") && !getenv("QG_UNINSTALLED")){
        qg_installed.item[11]=qg_available.item[11];qg_installed.mask|=QG_APP_BIT(11);
    }
    if(getenv("QG_CONTROL_MOCK") && !getenv("QG_UNINSTALLED")){
        qg_installed.item[APP_MAC_CONTROL]=qg_available.item[APP_MAC_CONTROL];
        qg_installed.mask|=QG_APP_BIT(APP_MAC_CONTROL);
    }
    if(getenv("QG_FULL_LIBRARY")){
        for(int id=9;id<=SHELL_MAX_APPS;++id){
            qg_package_t pkg=qg_available.item[9];pkg.id=id;
            snprintf(pkg.name,sizeof pkg.name,"卡片 %02d",id);
            qg_available.item[id]=qg_installed.item[id]=pkg;
            qg_available.mask|=QG_APP_BIT(id);
            qg_installed.mask|=QG_APP_BIT(id);
        }
    }
    shell_init_mask(&model,NULL,qg_installed.mask);
    if(getenv("QG_NATIVE_PREVIEW"))model.prefs.new_mask|=qg_installed.mask&QG_APP_BIT(11);
    int first = 1;
    if (argc > 1 && !strcmp(argv[1], "--portrait")) {
        model.prefs.landscape = 0;
        ++first;
    }
    lv_init();
    display = lv_display_create(model.prefs.landscape ? 480 : 320,
                                model.prefs.landscape ? 320 : 480);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, draw_a, draw_b, sizeof(draw_a), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    static const ui_platform_t callbacks = { .rotate = rotate, .backlight = backlight, .paint = paint };
    qg_preview_init(&info);
    if(getenv("QG_EXTERNAL_POWER"))info.external_power=true;
    if(getenv("QG_FULL_LIBRARY"))info.sd_ok=true;
    ui_init(&model, &callbacks, now_ms);
    wait_ms(256);
    report("init");
    for (int i = first; i < argc; ++i) {
        const char *a = argv[i];
        int x, y, x2, y2, ms = 224;
        if (!strncmp(a, "save:", 5)) save_png(a + 5);
        else if(sscanf(a,"down:%d,%d",&x,&y)==2){
            ui_pointer(true,x,y,now_ms);lv_refr_now(display);
        }
        else if(sscanf(a,"up:%d,%d",&x,&y)==2){
            ui_pointer(false,x,y,now_ms);wait_ms(96);
        }
        else if (sscanf(a,"key:%d",&x)==1){
            ui_button((qg_button_event_t)x,now_ms);wait_ms(208);
        }
        else if (sscanf(a,"light:%d",&x)==1){assert(brightness==x);}
        else if (sscanf(a,"lit:%d",&x)==1){assert(!!brightness==!!x);}
        else if (sscanf(a,"music:%d",&x)==1){
            qg_audio_state_t sample;qg_audio_snapshot(&sample);assert(sample.playing==!!x);
        }
        else if (sscanf(a,"timer:%d",&x)==1){assert((int)model.focus_state==x);}
        else if (sscanf(a, "wait:%d", &ms) == 1) wait_ms(ms);
        else if (sscanf(a, "drag:%d,%d,%d,%d,%d", &x, &y, &x2, &y2, &ms) >= 4)
            gesture(x, y, x2, y2, ms);
        else if (sscanf(a, "long:%d,%d", &x, &y) == 2) gesture(x, y, x, y, 750);
        else if (sscanf(a, "tap:%d,%d", &x, &y) == 2 || sscanf(a, "%d,%d", &x, &y) == 2)
            gesture(x, y, x, y, 64);
        else if (!strncmp(a,"value:",6)){assert(mock_loaded && !strcmp(ui_native_value(),a+6));}
        else if (!strcmp(a,"unloaded")){assert(!mock_loaded);}
        else if (sscanf(a,"turn:%d",&x)==1){
            qg_audio_state_t sample;qg_audio_snapshot(&sample);
            assert(sample.turn==(unsigned)x);
        }
        else if (sscanf(a,"phase:%d",&x)==1){
            qg_audio_state_t sample;qg_audio_snapshot(&sample);
            assert(sample.voice==(qg_voice_state_t)x);
        }
        else if (sscanf(a,"installed:%d",&x)==1){assert(shell_installed(&model,x));}
        else if (sscanf(a,"absent:%d",&x)==1){assert(!shell_installed(&model,x));}
        else if (!strncmp(a, "page:", 5)) {
            if (strcmp(a + 5, ui_page())) {
                fprintf(stderr, "Expected %s, got %s\n", a + 5, ui_page());
                return 1;
            }
        } else {
            fprintf(stderr, "Usage: %s [--portrait] [x,y | tap:x,y | long:x,y | "
                    "drag:x,y,x2,y2[,ms] | wait:ms | page:name | save:out.png] ...\n", argv[0]);
            return 2;
        }
        report(a);
    }
    lv_deinit();
    return 0;
}
