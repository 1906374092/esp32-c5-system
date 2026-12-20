// Qiguang OS — ESP32-C5-Touch-LCD-3.5-C.
#include "board.h"
#include "shell_ui.h"
#include "qg_packages.h"
#include "qg_native.h"
#include "qg_services.h"
#include "qg_link.h"
#include "qg_wireless.h"
#include "qg_deploy.h"
#include "qg_audio.h"
#include "qg_net.h"
#include "qg_ble.h"
#include "qg_media.h"
#include "esp_app_desc.h"
#include "esp_partition.h"
#ifdef QG_ACCEPTANCE
#include "hal/usb_serial_jtag_ll.h"
#endif
#include "esp_flash.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#define TAG "qiguang"
#define PREF_PART "qg_prefs"
enum { BUF_BYTES=12*1024 };
static lv_display_t *display;
static uint16_t *strips[2];
static shell_model_t model;
static system_info_t state={.battery=-1};
static QueueHandle_t sd_result, sd_request;
static uint32_t flushes, flush_errors;
static nvs_handle_t config;
static bool have_nvs;
static int64_t millis(void) { return esp_timer_get_time()/1000; }
static uint32_t ticks(void) { return (uint32_t)millis(); }

static void flush_wait(lv_display_t *d)
{
    esp_err_t err=board_flush_wait();
    if(err!=ESP_OK && ++flush_errors==1) ESP_LOGE(TAG,"panel drain: %s",esp_err_to_name(err));
}

static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *buf)
{
    ui_capture(a->x1,a->y1,a->x2-a->x1+1,a->y2-a->y1+1,(const uint16_t*)buf);
    esp_err_t err=board_flush(a->x1,a->y1,a->x2-a->x1+1,a->y2-a->y1+1,(uint16_t*)buf);
    if(err!=ESP_OK && ++flush_errors==1) ESP_LOGE(TAG,"panel transfer: %s",esp_err_to_name(err));
    ++flushes;
    // LVGL can draw strip N+1 while DMA transfers strip N. Never leave the mutex
    // held across the idle period following the last strip of a frame.
    if(err!=ESP_OK || lv_display_flush_is_last(d)){
        flush_wait(d);
        lv_display_flush_ready(d);
    }
}

// Called synchronously on the display task outside LVGL refresh. Drain any
// pending frame before borrowing its two DMA buffers for the moving band.
static bool paint(int x,int y,int w,int h,ui_scanline_t fill)
{
    if(w<1 || h<1)return false;
    lv_refr_now(display);
    int count=BUF_BYTES/(w*2),bank=0;
    esp_err_t err=ESP_OK;
    while(h && err==ESP_OK){
        int n=h<count?h:count;
        uint16_t *buf=strips[bank];bank^=1;
        for(int i=0;i<n;i++)fill(buf+i*w,x,y+i,w);
        err=board_flush_wait();
        if(err==ESP_OK)err=board_flush(x,y,w,n,buf);
        ++flushes;
        y+=n;h-=n;
    }
    if(board_flush_wait()!=ESP_OK || err!=ESP_OK){++flush_errors;return false;}
    return true;
}

static bool rotate(bool land)
{
    if(board_rotate(land)!=ESP_OK) return false;
    lv_display_set_resolution(display,land?480:320,land?320:480);
    ESP_LOGI(TAG,"rotation %s",land?"480x320":"320x480");
    return true;
}

static bool write_prefs(const shell_prefs_t *prefs)
{
    if(!have_nvs) return false;
    esp_err_t rc=nvs_set_blob(config,"desktop",prefs,sizeof(*prefs));
    if(rc==ESP_OK) rc=nvs_commit(config);
    if(rc!=ESP_OK) ESP_LOGE(TAG,"save settings: %s",esp_err_to_name(rc));
    return rc==ESP_OK;
}

// The desktop blob stays compatible with 0.6. Each app has an independent
// atomic NVS record. A one-byte tombstone distinguishes removal from first boot.
static EXT_RAM_BSS_ATTR qg_catalog_t indexed;
static void package_key(char *key,app_id_t id){snprintf(key,10,"pkg%02u",(unsigned)id);}
static void installed_apps(void)
{
    qg_catalog_defaults(&qg_installed,false);
    if(!have_nvs)return;
    for(app_id_t id=1;id<=SHELL_MAX_APPS;id++){
        if(id==APP_SETTINGS)continue;
        char key[10];package_key(key,id);
        qg_package_t item={0};
        size_t size=sizeof item;
        esp_err_t err=nvs_get_blob(config,key,&item,&size);
        if(err==ESP_ERR_NVS_NOT_FOUND)continue;
        if(err==ESP_OK && size==sizeof item && qg_package_valid(id,&item)){
            qg_installed.item[id]=item;
            qg_installed.mask|=QG_APP_BIT(id);
        }else{
            qg_installed.mask&=~QG_APP_BIT(id);
            memset(&qg_installed.item[id],0,sizeof item);
            if(err!=ESP_OK||size!=1||item.abi)ESP_LOGW(TAG,"invalid app record %u",id);
        }
    }
    ESP_LOGI(TAG,"installed apps=%d",__builtin_popcount(qg_installed.mask));
}
static void load_prefs(void)
{
    shell_prefs_t p={0};
    size_t size=sizeof(p);
    esp_err_t rc=nvs_flash_init_partition(PREF_PART);
    if(rc==ESP_OK) rc=nvs_open_from_partition(PREF_PART,"qiguang",NVS_READWRITE,&config);
    have_nvs=rc==ESP_OK;
    if(have_nvs) rc=nvs_get_blob(config,"desktop",&p,&size);
    bool saved=rc==ESP_OK && size==sizeof(p);
    installed_apps();
    bool changed=shell_init_mask(&model,saved?&p:NULL,qg_installed.mask);
    state.fault=!have_nvs || (!saved && rc!=ESP_ERR_NVS_NOT_FOUND);
    uint8_t migrated=0;
    if(!state.fault && nvs_get_u8(config,"dawn_layout",&migrated)==ESP_ERR_NVS_NOT_FOUND){
        // Preserve a user's deliberate return to the previous order on later boots.
        if(saved && shell_migrate_stock(&model))changed=true;
        if(nvs_set_u8(config,"dawn_layout",1)!=ESP_OK)state.fault=true;
        else changed=true;
    }
    if(!state.fault && changed) state.fault=!write_prefs(&model.prefs);
    ESP_LOGI(TAG,"user prefs %s, landscape=%d brightness=%u sleep=%u",
             state.fault?"unavailable":saved?"loaded":"initialized",model.prefs.landscape,
             model.prefs.brightness,model.prefs.sleep_s);
}

bool qg_option_get(const char *k,uint8_t *v){return have_nvs && nvs_get_u8(config,k,v)==ESP_OK;}
bool qg_option_set(const char *k,uint8_t v){return have_nvs && nvs_set_u8(config,k,v)==ESP_OK && nvs_commit(config)==ESP_OK;}
typedef struct { bool mount, market, install, launch; app_id_t id; } sd_command_t;
typedef struct { bool mounted, tested, success, seeded; sd_command_t job; uint32_t stack_margin; uint64_t total,free; char msg[52]; } sd_report_t;
static bool submit_sd(sd_command_t job)
{
    if(qg_wire_locked() || !sd_request || !state.sd_checked || xQueueSend(sd_request,&job,0)!=pdTRUE) return false;
    state.sd_checked=false;return true;
}
static int64_t launch_started_us;
bool qg_launch_request(app_id_t id)
{
    if(!state.sd_ok || !shell_installed(&model,id) || qg_installed.item[id].route!=QG_NATIVE_ROUTE)return false;
    launch_started_us=esp_timer_get_time();
    return submit_sd((sd_command_t){.mount=true,.launch=true,.id=id});
}
bool qg_storage(bool mount)
{
    if(!mount && qg_services_sd_busy())return false;
    return submit_sd((sd_command_t){.mount=mount});
}
bool qg_market_request(app_id_t id,bool install)
{
    if(id> SHELL_MAX_APPS || id==APP_SETTINGS || !state.sd_ok || (id && !have_nvs))return false;
    if(id && (shell_installed(&model,id)==install || !(qg_available.mask&QG_APP_BIT(id))))return false;
    return submit_sd((sd_command_t){.market=true,.mount=true,.install=install,.id=id});
}
static bool write_package_record(const char *key,const qg_package_t *pack,bool install)
{
    uint8_t zero=0;
    const void *data=install?(const void *)pack:&zero;
    size_t bytes=install?sizeof *pack:1;
    if(nvs_set_blob(config,key,data,bytes)!=ESP_OK || nvs_commit(config)!=ESP_OK)return false;
    qg_package_t check={0};
    size_t len=sizeof check;
    return nvs_get_blob(config,key,&check,&len)==ESP_OK && len==bytes && !memcmp(data,&check,len);
}

bool qg_wire_commit(app_id_t id,const qg_package_t *p,bool install)
{
    if(!have_nvs || id<10 || id>SHELL_MAX_APPS || p->id!=id ||
       !qg_package_valid(id,p) || p->route!=QG_NATIVE_ROUTE)return false;
    char key[10];package_key(key,id);
    if(write_package_record(key,p,install))return true;
    // Verify the last durable record before reporting a failed commit to the
    // file transaction. Preserve the previous version if verification failed.
    bool prior=(qg_installed.mask&QG_APP_BIT(id))!=0;
    if(!write_package_record(key,&qg_installed.item[id],prior))
        ESP_LOGE(TAG,"cannot verify application record %u",id);
    return false;
}

static bool persist_package(app_id_t id,bool install)
{
    // Re-read at confirmation, so swapping or editing the card cannot replace
    // the selected package while the user is viewing its details.
    const qg_package_t *pack=&indexed.item[id];
    if(!qg_package_check(QG_TF_BASE,id,pack))return false;
    if(!install && memcmp(pack,&qg_installed.item[id],sizeof *pack))return false;
    char key[10];package_key(key,id);
    return write_package_record(key,pack,install);
}

#ifdef QG_LIBRARY_TEST
// Dedicated build only. Never update an existing key, package, or layout.
static void check_library(void)
{
    const char *key="lib_probe";
    size_t len=0;
    if(!have_nvs || nvs_get_blob(config,key,NULL,&len)!=ESP_ERR_NVS_NOT_FOUND)return;
    const qg_package_t *p=&indexed.item[QG_FIRST_CARD];
    if(!qg_package_check(QG_TF_BASE,QG_FIRST_CARD,p))return;
    qg_package_t check={0};
    len=sizeof check;
    bool install=write_package_record(key,p,true) &&
        nvs_get_blob(config,key,&check,&len)==ESP_OK && len==sizeof check &&
        qg_package_valid(QG_FIRST_CARD,&check);
    bool remove=install && write_package_record(key,p,false);
    bool reinstall=remove && write_package_record(key,p,true);
    bool restored=nvs_erase_key(config,key)==ESP_OK && nvs_commit(config)==ESP_OK &&
        nvs_get_blob(config,key,NULL,&len)==ESP_ERR_NVS_NOT_FOUND;
    ESP_LOGI(TAG,"library probe install=%d remove=%d reinstall=%d restored=%d stack=%u",
        install,remove,reinstall,restored,(unsigned)uxTaskGetStackHighWaterMark(NULL));
}
#endif

#ifdef QG_ACCEPTANCE
// Only the separate acceptance build creates this exclusive, temporary file.
static bool sd_check(void)
{
    enum { BLOCK=8192, BLOCKS=64 };
    uint32_t *p=heap_caps_malloc(BLOCK,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    if(!p) return false;
    char path[44];
    snprintf(path,sizeof path,"/sdcard/QG%06lX.TMP",(unsigned long)(ticks()&0xffffff));
    int fd=open(path,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0){free(p);return false;}
    bool ok=true;
    for(int k=0;k<BLOCKS && ok;k++){
        for(int j=0;j<BLOCK/4;j++) p[j]=0x651e30a1u*(j+k*BLOCK/4+1);
        ok=write(fd,p,BLOCK)==BLOCK;
    }
    if(fsync(fd)!=0) ok=false;
    if(close(fd)!=0) ok=false;
    fd=open(path,O_RDONLY);
    if(fd<0) ok=false;
    for(int k=0;k<BLOCKS && ok;k++){
        memset(p,0,BLOCK);
        if(read(fd,p,BLOCK)!=BLOCK){ok=false;break;}
        for(int j=0;j<BLOCK/4;j++) if(p[j]!=0x651e30a1u*(j+k*BLOCK/4+1)){ok=false;break;}
    }
    if(fd>=0 && close(fd)!=0) ok=false;
    if(unlink(path)!=0 || access(path,F_OK)==0) ok=false;
    free(p);
    return ok;
}
#endif

#ifdef QG_NATIVE_TEST
static void log_memory(void);
#include "../tests/native_device.inc"
#endif
static void storage_task(void *arg)
{
    sd_command_t job={.mount=true};
    do {
        const bool mount=job.mount;
        sd_report_t r={.job=job};
        if(job.launch){
            char path[96];
            r.success=board_sd_ready() && qg_native_path(path,sizeof path,QG_TF_BASE,job.id) &&
                qg_native_load(path,job.id,qg_installed.item[job.id].native.digest);
            r.stack_margin=uxTaskGetStackHighWaterMark(NULL);
            xQueueOverwrite(sd_result,&r);
            continue;
        }
        esp_err_t err=ESP_OK;
        bool recheck=mount && board_sd_ready();
        if(mount) err=board_mount_sd();
        else {
            board_sd_guard(true);
            if(qg_services_sd_busy() || qg_audio_sd_busy() || !qg_media_quiesce(3000)) err=ESP_ERR_INVALID_STATE;
            else err=board_unmount_sd();
            board_sd_guard(false);
        }
        if(board_sd_ready()) {
            r.mounted=esp_vfs_fat_info("/sdcard",&r.total,&r.free)==ESP_OK;
            if(!r.mounted && err==ESP_OK){
                err=ESP_FAIL;
                // Keep VFS alive while any client owns an open file.
                board_sd_guard(true);
                if(!qg_services_sd_busy() && !qg_audio_sd_busy() && qg_media_quiesce(2000)){
                    board_unmount_sd();recheck=false;
                }
                board_sd_guard(false);
            }
        }
        if(err==ESP_ERR_INVALID_STATE) strcpy(r.msg,"文件使用中，请先停止播放");
        else if(err!=ESP_OK) snprintf(r.msg,sizeof r.msg,"%s",esp_err_to_name(err));
        else strcpy(r.msg,r.mounted?"已挂载":"已卸载，可取出");
#ifdef QG_ACCEPTANCE
        if(r.mounted && r.total==UINT64_C(127832948736) && r.free>2*1024*1024) r.tested=sd_check();
#endif
        if(!r.mounted) memset(&indexed,0,sizeof indexed);
        else if(job.id) {
            r.success=persist_package(job.id,job.install);
            ESP_LOGI(TAG,"app %u install=%d verified=%d",job.id,job.install,r.success);
        }else if(!recheck||job.market){
#ifdef QG_NATIVE_TEST
            bool same=!recheck && seed_calculator();
#endif
            if(have_nvs)qg_deploy_recover(QG_TF_BASE,&qg_installed);
            r.success=qg_catalog_scan(QG_TF_BASE,&indexed);
#ifdef QG_NATIVE_TEST
            r.seeded=same && r.success && bench_install();
            ESP_LOGI("qg_perf","seeded=%d stack=%u",r.seeded,(unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
            ESP_LOGI(TAG,"TF library packages=%d rejected=%d",__builtin_popcount(indexed.mask),
                     __builtin_popcount(indexed.rejected));
#ifdef QG_LIBRARY_TEST
            if(!recheck && r.success)check_library();
#endif
        }
        if(!recheck) qg_media_rescan();
        xQueueOverwrite(sd_result,&r);
    } while(xQueueReceive(sd_request,&job,portMAX_DELAY));
    vTaskDelete(NULL);
}

static void log_memory(void)
{
    const unsigned caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA;
    ESP_LOGI(TAG,"internal=%u largest_dma=%u PSRAM_free=%u stack_min=%u flushes=%lu errors=%lu",
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL),heap_caps_get_largest_free_block(caps),
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM),(unsigned)uxTaskGetStackHighWaterMark(NULL),
        (unsigned long)flushes,(unsigned long)flush_errors);
}

#ifdef QG_ACCEPTANCE
// One-time provisioning for a stopped RTC. Disabled in the user build.
static void sync_invalid_clock(void)
{
    if(state.rtc_valid) return;
    ESP_LOGI(TAG,"RTC_SYNC_REQUEST");
    int64_t end=millis()+5000;
    char line[65]={0};
    size_t n=0;
    while(millis()<end && n<64){
        n+=usb_serial_jtag_ll_read_rxfifo((unsigned char*)line+n,64-n);
        if(memchr(line,'\n',n)) break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    int year,month,day,hour,minute,second,weekday;
    if(sscanf(line,"QGCLOCK %4d %2d %2d %2d %2d %2d %1d",&year,&month,&day,&hour,&minute,&second,&weekday)==7){
        struct tm local={.tm_year=year-1900,.tm_mon=month-1,.tm_mday=day,.tm_hour=hour,
                         .tm_min=minute,.tm_sec=second,.tm_wday=weekday};
        state.rtc_valid=board_rtc_set_if_invalid(&local) && board_rtc_read(&state.local);
    }
    ESP_LOGI(TAG,"RTC synchronized=%d",state.rtc_valid);
}

static void acceptance(void)
{
    // Synthetic events exercise the real renderer and NVS, not the physical digitizer.
    const struct { int x,y,dx,dy; const char *page; uint8_t count,land,focus; } seq[]={
        {202,225,0,0,"focus",1,1,FOCUS_IDLE}, {337,166,0,0,"focus",1,1,FOCUS_RUNNING},
        {240,305,0,0,"home",1,1,FOCUS_RUNNING}, {431,225,0,0,"settings",2,1,FOCUS_RUNNING},
        {401,92,0,0,"display",2,1,FOCUS_RUNNING},
        {404,145,0,0,"display",2,0,FOCUS_RUNNING}, {191,185,0,0,"display",2,1,FOCUS_RUNNING},
        {240,307,0,0,"home",2,1,FOCUS_RUNNING}, {437,295,0,0,"tasks",2,1,FOCUS_RUNNING},
        {315,160,-170,0,"tasks",2,1,FOCUS_RUNNING}, {240,160,0,0,"focus",2,1,FOCUS_RUNNING},
        {240,306,0,-140,"tasks",2,1,FOCUS_RUNNING}, {240,164,0,-100,"tasks",1,1,FOCUS_IDLE},
        {340,88,0,0,"tasks",0,1,FOCUS_IDLE}, {240,307,0,0,"home",0,1,FOCUS_IDLE},
    };
    shell_prefs_t initial=model.prefs, verify;
    size_t n=sizeof verify;
    bool ok=initial.landscape && shell_slot(&model,APP_FOCUS)==2;
    for(size_t i=0;i<sizeof seq/sizeof seq[0] && ok;i++){
        int x=seq[i].x,y=seq[i].y;
        int64_t start=millis();
        ui_pointer(true,x,y,start);
        lv_refr_now(display);
        int64_t first_ms=millis()-start;
        if(seq[i].dx || seq[i].dy)
            ui_pointer(true,x+seq[i].dx,y+seq[i].dy,millis());
        ui_pointer(false,x+seq[i].dx,y+seq[i].dy,millis());
        ui_update(&state,millis());
        lv_refr_now(display);
        ok=!strcmp(ui_page(),seq[i].page) && model.prefs.landscape==seq[i].land &&
           model.recent_count==seq[i].count && model.focus_state==seq[i].focus;
        if(i==5 && ok){
            ok=write_prefs(&model.prefs) && nvs_get_blob(config,"desktop",&verify,&n)==ESP_OK &&
               n==sizeof verify && memcmp(&verify,&model.prefs,n)==0;
        }
        ESP_LOGI(TAG,"test %u: %s landscape=%u tasks=%u focus=%u press_ms=%lld elapsed_ms=%lld %s",
            (unsigned)i,ui_page(),model.prefs.landscape,model.recent_count,model.focus_state,
            first_ms,millis()-start,ok?"PASS":"FAIL");
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    bool passed=ok && !flush_errors;
    if(!model.prefs.landscape) rotate(true);
    bool restored=write_prefs(&initial);
    shell_init(&model,&initial);
    const ui_platform_t ops={rotate,board_brightness,paint};
    ui_init(&model,&ops,millis());
    ui_update(&state,millis());
    lv_refr_now(display);
    ESP_LOGI(TAG,"acceptance: UI/rotation/focus/NVS %s prefs_restored=%d",
        passed&&restored?"PASS":"FAIL",restored);
}
#endif

#ifdef QG_DIAGNOSTICS
// No sensor image is saved, no pairing, mic or uploads. Test image only.
static void diagnostic_tick(int64_t now)
{
    static int64_t start;
    static int stage;
    static EXT_RAM_BSS_ATTR qg_net_state_t wifi;
    static EXT_RAM_BSS_ATTR qg_ble_state_t radio;
    static bool previous;
    static uint32_t frames;
    if(!start){
        start=now;
        esp_reset_reason_t reason=esp_reset_reason();
        if(reason==ESP_RST_PANIC || reason==ESP_RST_TASK_WDT || reason==ESP_RST_INT_WDT) stage=6;
    }
    if(stage>=6 || !state.sd_checked) return;
    int64_t elapsed=now-start;
    if(!stage && elapsed>1800){
        qg_net_snapshot(&wifi);
        qg_ble_snapshot(&radio);
        previous=radio.enabled;

        if(wifi.enabled && !wifi.configured) qg_wifi_scan();
        stage=1;
    }else if(stage==1 && elapsed>4300){
        if(!radio.enabled)qg_ble_request(BT_ON,0);
        stage=2;log_memory();
    }else if(stage==2 && elapsed>6800){
        qg_ble_request(BT_SEARCH,0);stage=3;log_memory();
    }else if(stage==3 && elapsed>9500){
        qg_media_state_t m;
        qg_media_state(&m);frames=m.frame;
        qg_media_view(MEDIA_CAMERA,true,0,334,222);stage=4;
    }else if(stage==4 && elapsed<=13700){
        // A producer waits while the previously published frame is still pending.
        (void)qg_media_frame();
    }else if(stage==4 && elapsed>13700){
        qg_media_state_t m;
        qg_media_state(&m);
        ESP_LOGI(TAG,"BF3901 preview ready=%d frame_delta=%lu",m.camera_ready,(unsigned long)(m.frame-frames));
        qg_media_view(MEDIA_OFF,true,0,0,0);
        stage=5;
    }else if(stage==5 && elapsed>18200){
        qg_net_snapshot(&wifi);qg_ble_snapshot(&radio);
        ESP_LOGI(TAG,"diagnostics wifi_scan=%d ble_scan=%d",wifi.scan_count,radio.count);
        if(!previous) qg_ble_request(BT_OFF,0);
        log_memory();stage=6;
        if(!wifi.configured && !strcmp(ui_page(),"home")) ui_setup_network();
    }
}
#endif

#ifdef QG_RENDER_TEST
#include "../tests/render_device.inc"
#ifdef QG_PULSE_TEST
#include "../tests/sundial_device.inc"
#include "../tests/pulse_device.inc"
#endif
#ifdef QG_SERVICE_TEST
#include "../tests/service_device.inc"
#endif
#endif
#ifdef QG_WIRE_TEST
#include "../tests/wire_device.inc"
#endif
void app_main(void)
{
    uint32_t flash=0;
    esp_flash_get_size(esp_flash_default_chip,&flash);
    ESP_LOGI(TAG,"Qiguang OS 0.20.0 | flash=%lu PSRAM=%u",(unsigned long)flash,esp_psram_get_size());
    state.flash_mb=flash>>20;state.ram_mb=esp_psram_get_size()>>20;
    const esp_app_desc_t *app=esp_app_get_description();
    snprintf(state.version,sizeof state.version,"%.12s · %02x%02x%02x",app->version,app->app_elf_sha256[0],app->app_elf_sha256[1],app->app_elf_sha256[2]);
    const esp_partition_t *nv=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_NVS,"nvs");
    if(!nv || nv->address!=0x9c0000 || nvs_flash_init()!=ESP_OK){
        ESP_LOGE(TAG,"private NVS not available, verify partition table");return;
    }
    load_prefs();
    if(board_init()!=ESP_OK){ESP_LOGE(TAG,"board init failed");return;}
    if(!model.prefs.landscape && board_rotate(false)!=ESP_OK) model.prefs.landscape=1;
    lv_init();
    lv_tick_set_cb(ticks);
    display=lv_display_create(model.prefs.landscape?480:320,model.prefs.landscape?320:480);
    uint8_t *a=heap_caps_malloc(BUF_BYTES,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
    uint8_t *b=heap_caps_malloc(BUF_BYTES,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
    if(!display || !a || !b){ESP_LOGE(TAG,"display allocation failure");return;}
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    strips[0]=(uint16_t*)a;strips[1]=(uint16_t*)b;
    lv_display_set_buffers(display,a,b,BUF_BYTES,LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    lv_display_set_flush_wait_cb(display,flush_wait);
    state.rtc_valid=board_rtc_read(&state.local);
    state.battery=board_battery_percent();
    state.charging=board_charging();
    state.external_power=board_external_power();
    const ui_platform_t ops={rotate,board_brightness,paint};
    qg_media_enable(shell_installed(&model,APP_CAMERA)||shell_installed(&model,APP_PHOTOS));
    qg_media_init();
    qg_net_init();
    qg_weather_enable(shell_installed(&model,APP_WEATHER));
    qg_ble_init();
    qg_audio_init();
    qg_link_init();
    esp_err_t keys=board_buttons_init();
    if(keys!=ESP_OK)ESP_LOGW(TAG,"physical buttons unavailable: %s",esp_err_to_name(keys));
    else ESP_LOGI(TAG,"physical buttons ready");
    ui_init(&model,&ops,millis());
    ui_update(&state,millis());
    lv_refr_now(display);
    board_brightness(model.prefs.brightness);
    ESP_LOGI(TAG,"desktop ready rtc=%d battery=%d charging=%d",state.rtc_valid,state.battery,state.charging);
    log_memory();
    // The storage worker must not reacquire SPI ahead of waiting UI work.
    vTaskPrioritySet(NULL,5);
    sd_result=xQueueCreate(1,sizeof(sd_report_t));
    sd_request=xQueueCreate(1,sizeof(sd_command_t));
    if(!sd_request || !sd_result || xTaskCreate(storage_task,"qg_sd",8192,NULL,3,NULL)!=pdPASS)
        state.sd_checked=true;
#ifdef QG_ACCEPTANCE
    acceptance();
    sync_invalid_clock();
#endif
    shell_prefs_t last=model.prefs;
    int64_t dirty=0, clock_at=millis()+1000, power_at=millis()+5000;
#ifdef QG_NATIVE_TEST
    bool test_due=false;
#endif
#ifdef QG_RENDER_TEST
#ifdef QG_PULSE_TEST
    bool render_due=false;
#else
    bool render_due=esp_reset_reason()!=ESP_RST_PANIC;
#endif
#endif
    bool down=false;
    int tx=0,ty=0;
    for(;;){
        int64_t now=millis();
#ifdef QG_DIAGNOSTICS
        diagnostic_tick(now);
#endif
        sd_report_t r;
        if(!state.sd_checked && !down && sd_result && xQueueReceive(sd_result,&r,0)==pdTRUE){
            state.sd_checked=true;
            if(r.job.launch){
                ui_launch_result(r.job.id,r.success);
                if(r.success && qg_native_span()){
                    // Include both normal queue polling and the last LCD DMA transfer.
                    lv_refr_now(display);
                    int64_t frame_us=esp_timer_get_time()-launch_started_us;
                    ESP_LOGI("qg_native","app=%u frame_us=%lld sd_stack_min=%lu",
                             r.job.id,(long long)frame_us,(unsigned long)r.stack_margin);
                }
                now=millis();
            }else{
                state.sd_ok=r.mounted;state.sd_tested=r.tested;
                state.sd_total=r.total;state.sd_free=r.free;
                memcpy(state.sd_status,r.msg,sizeof r.msg);
                qg_available=indexed;
#ifdef QG_NATIVE_TEST
                if(r.seeded){
                    if(!shell_installed(&model,11)){
                        qg_installed.item[11]=indexed.item[11];qg_installed.mask|=QG_APP_BIT(11);
                        shell_deploy(&model,11,true);
                    }
                    test_due=esp_reset_reason()!=ESP_RST_PANIC;
                }
#endif
                if(r.job.market) ui_market_result(r.job.id,r.job.install,r.success);
                ESP_LOGI(TAG,"TF ready=%d total=%llu free=%llu",r.mounted,r.total,r.free);
                log_memory();
            }
        }
        qg_wire_tick(&state,&indexed,have_nvs);
        int x,y;
        bool touched=board_touch(&x,&y);
#ifdef QG_PULSE_TEST
        if(!touched && !down && state.sd_checked && state.sd_ok)pulse_test_tick();
        sd_test_power();
        now=millis();
#endif
#ifdef QG_WIRE_TEST
        wire_test_tick(touched);
#endif
#ifdef QG_RENDER_TEST
        if(touched)render_due=false;
        if(render_due && now>29000 && !down && state.sd_checked){
            render_due=false;
            render_benchmark();
#ifdef QG_SERVICE_TEST
            service_benchmark();
#endif
            continue;
        }
#endif
#ifdef QG_NATIVE_TEST
        if(touched)test_due=false;
        if(test_due && now>32000 && !down && state.sd_checked){
            test_due=false;
            benchmark();continue;
        }
#endif
        if(touched){tx=x;ty=y;}
        if(touched||down) ui_pointer(touched,tx,ty,now);
        if(down&&!touched) ESP_LOGI(TAG,"page %s",ui_page());
        down=touched;
        if(!down && keys==ESP_OK){
            qg_button_event_t key=board_button_next();
            if(key!=QG_BTN_NONE){
                ui_button(key,now);
#ifdef QG_PULSE_TEST
                ESP_LOGI("pulse","key=%d page=%s",key,ui_page());
#endif
                now=millis();
            }
        }
        if(now>=clock_at){state.rtc_valid=board_rtc_read(&state.local);clock_at=now+1000;}
        if(now>=power_at){
            state.battery=board_battery_percent();
            state.charging=board_charging();
            state.external_power=board_external_power();
            power_at=now+5000;
        }
        ui_update(&state,now);
        if(memcmp(&last,&model.prefs,sizeof(last))){
            last=model.prefs;dirty=now+450;
        }
        if(dirty && now>=dirty && !down){
            state.fault=!write_prefs(&last);
            dirty=0;
        }
        uint32_t delay=lv_timer_handler();
        ui_render_idle();
        unsigned poll=ui_poll_ms();
        if(delay>poll || (poll>10 && !down))delay=poll;
        vTaskDelay(pdMS_TO_TICKS(delay?delay:1));
    }
}
