// Hardware-only benchmark. Compiled out of the shipped application.
// Runs the same UI, LCD DMA and touch dispatcher in both tests.
#include <sys/stat.h>
#include <errno.h>
extern const uint8_t calc_start[] asm("_binary_11_qapp_start");
extern const uint8_t calc_end[] asm("_binary_11_qapp_end");
void ui_bench_open(bool builtin);
void ui_bench_exit(void);
const char *ui_bench_value(void);

static bool seed_calculator(void)
{
    const char *path=QG_TF_BASE "/QGApps/V1/11.qapp";
    const char *tmp=QG_TF_BASE "/QGApps/V1/11.qapp.new";
    struct stat st;
    if(!have_nvs || !stat(QG_TF_BASE "/QGApps/V1/11.qga",&st) || errno!=ENOENT)return false;
    const size_t n=calc_end-calc_start;
    if(stat(path,&st)){
        if(errno!=ENOENT)return false;
        int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
        if(fd<0)return false;
        bool ok=write(fd,calc_start,n)==(ssize_t)n && fsync(fd)==0;
        if(close(fd))ok=false;
        qg_native_info_t candidate;
        if(!ok || !qg_native_probe(tmp,11,&candidate) || stat(path,&st)==0 ||
           errno!=ENOENT || rename(tmp,path)){
            unlink(tmp);
            return false;
        }
    }
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    uint8_t b[512];
    bool ok=true;
    for(size_t i=0;i<n && ok;i+=sizeof b){
        size_t len=n-i<sizeof b?n-i:sizeof b;
        ok=fread(b,1,len,f)==len && !memcmp(calc_start+i,b,len);
    }
    ok=ok && fgetc(f)==EOF && feof(f) && !ferror(f);
    return !fclose(f)&&ok;
}

static bool bench_install(void)
{
    const qg_package_t *pkg=&indexed.item[11];
    if(pkg->route!=QG_NATIVE_ROUTE || !(indexed.mask&QG_APP_BIT(11)))return false;
    if(shell_installed(&model,11))return !memcmp(pkg,&qg_installed.item[11],sizeof *pkg);
    char key[10];package_key(key,11);
    size_t n=0;
    if(nvs_get_blob(config,key,NULL,&n)!=ESP_ERR_NVS_NOT_FOUND)return false;
    return persist_package(11,true);
}

static int free_ext(void){return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);}
static int free_int(void){return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);}
static unsigned us_since(int64_t t){return (unsigned)(esp_timer_get_time()-t);}

static bool measure_calc(bool builtin,int cycle)
{
    const char *kind=builtin?"static":"module";
    // Same initial page and display pipeline, no leftover pending flush.
    lv_refr_now(display);
    int ext=free_ext(),intr=free_int();
    uint32_t initial=flushes;
    if(heap_caps_monitor_local_minimum_free_size_start()!=ESP_OK)return false;
    int64_t start=esp_timer_get_time();
    ui_bench_open(builtin);
    if(!builtin){
        sd_report_t r;
        if(xQueueReceive(sd_result,&r,pdMS_TO_TICKS(3000))!=pdTRUE || !r.job.launch)return false;
        state.sd_checked=true;
        ui_launch_result(11,r.success);
    }
    unsigned draw=us_since(start);
    lv_refr_now(display);
    unsigned startup=us_since(start);
    unsigned strips=flushes-initial;
    if(strcmp(ui_page(),"native") || strcmp(ui_bench_value(),"0"))return false;
    int res=free_ext(),res_i=free_int();
    int peak=ext-(int)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    int peak_i=intr-(int)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if(heap_caps_monitor_local_minimum_free_size_stop()!=ESP_OK)return false;
    qg_native_timing_t times=builtin?(qg_native_timing_t){0}:qg_native_timing();
    unsigned span=builtin?0:qg_native_span();
    // Press feedback, then dispatch release and complete the actual changed pixels.
    // The test omits human dwell and the physical finger's polling delay.
    static const int keys[][2]={{221,190},{293,190},{437,190},{365,190},{221,136},{437,243}};
    unsigned latency[6],press_us=0;
    for(int i=0;i<6;i++){
        int x=keys[i][0],y=keys[i][1];
        int64_t t=esp_timer_get_time();
        ui_pointer(true,x,y,millis());
        lv_refr_now(display);
        press_us+=us_since(t);
        t=esp_timer_get_time();
        ui_pointer(false,x,y,millis());
        lv_refr_now(display);
        latency[i]=us_since(t);
    }
    if(strcmp(ui_bench_value(),"46"))return false;
    int64_t leave=esp_timer_get_time();
    ui_bench_exit();
    lv_refr_now(display);
    unsigned exit_us=us_since(leave);
    if(qg_native_span() || strcmp(ui_page(),"home"))return false;
    ESP_LOGI("qg_perf","%s %d %u %u %u %u %u %u %d %d %d %d %d %d %d %d %u %u %u %u %u %u %u %u %u",
        kind,cycle,startup,draw,(unsigned)times.read_us,(unsigned)times.verify_us,(unsigned)times.relocate_us,span,
        ext-res,intr-res_i,peak,peak_i,ext,intr,free_ext(),free_int(),strips,exit_us,press_us,
        latency[0],latency[1],latency[2],latency[3],latency[4],latency[5]);
    vTaskDelay(pdMS_TO_TICKS(8));
    return true;
}
static unsigned tap_panel(int x,int y)
{
    ui_pointer(true,x,y,millis());
    lv_refr_now(display);
    int64_t t=esp_timer_get_time();
    ui_pointer(false,x,y,millis());
    lv_refr_now(display);
    return us_since(t);
}

static bool complete_launch(void)
{
    sd_report_t r;
    if(xQueueReceive(sd_result,&r,pdMS_TO_TICKS(3000))!=pdTRUE || !r.job.launch)return false;
    state.sd_checked=true;
    ui_launch_result(11,r.success);
    lv_refr_now(display);
    return !strcmp(ui_page(),"native") && qg_native_span()>0;
}

// Keep the visible Settings and Focus cards identical across both samples.
// With the module suspended, its card is just out of view in the third slot.
static bool measure_recents(bool suspended,int n)
{
    shell_model_t old=model;
    if(model.recent_count)return false;
    if(suspended){
        ui_bench_open(false);
        if(!complete_launch() || strcmp(ui_bench_value(),"0"))return false;
        tap_panel(221,190);
        if(strcmp(ui_bench_value(),"1"))return false;
        tap_panel(240,305);
        if(strcmp(ui_page(),"home") || qg_native_span())return false;
    }
    if(!shell_open(&model,APP_FOCUS) || !shell_open(&model,APP_SETTINGS))return false;
    int ext=free_ext(),intr=free_int();
    unsigned enter_us=tap_panel(440,298);
    if(strcmp(ui_page(),"tasks"))return false;
    unsigned samples[10];
    ui_pointer(true,230,161,millis());
    for(int i=0;i<10;i++){
        int dx=18*(i<6?i+1:11-i);
        uint32_t before=flushes;
        int64_t t=esp_timer_get_time();
        ui_pointer(true,230-dx,161,millis());
        lv_refr_now(display);
        samples[i]=us_since(t);
        if(flushes==before)return false;
    }
    ui_pointer(false,194,161,millis());
    lv_refr_now(display);
    unsigned home_us=tap_panel(240,305);
    if(strcmp(ui_page(),"home"))return false;
    shell_close(&model,APP_SETTINGS);
    shell_close(&model,APP_FOCUS);
    unsigned resume_us=0;
    if(suspended){
        tap_panel(440,298);
        if(strcmp(ui_page(),"tasks"))return false;
        int64_t t=esp_timer_get_time();
        tap_panel(223,138);
        if(!complete_launch() || strcmp(ui_bench_value(),"1"))return false;
        resume_us=us_since(t);
        ui_bench_exit();
        lv_refr_now(display);
    }
    if(qg_native_span() || model.recent_count)return false;
    model=old;
    ESP_LOGI("qg_perf","cards %d %d %d %d %u %u %u %u %u %u %u %u %u %u %u %u %u",
        suspended,n,ext,intr,enter_us,home_us,resume_us,samples[0],samples[1],samples[2],
        samples[3],samples[4],samples[5],samples[6],samples[7],samples[8],samples[9]);
    vTaskDelay(pdMS_TO_TICKS(8));
    return true;
}


static void benchmark(void)
{
    if(!model.prefs.landscape || strcmp(ui_page(),"home") || !shell_installed(&model,11) ||
       model.prefs.hidden_mask&QG_APP_BIT(11))return;
    shell_model_t saved=model;
    esp_log_level_set("ELF",ESP_LOG_WARN);
    ESP_LOGI("qg_perf","start size=%u", (unsigned)(calc_end-calc_start));
    board_brightness(0);
    bool ok=true;
    uint32_t errors=flush_errors;
    for(int n=0;n<100 && ok;n++){
        if(n%4==0)ok=measure_calc(true,n);
        if(ok)ok=measure_calc(false,n);
    }
    for(int n=0;n<10 && ok;n++){
        ok=measure_recents(n%2==1,n) && measure_recents(n%2==0,n);
    }
    if(!strcmp(ui_page(),"native"))ui_bench_exit();
    model=saved;
    board_brightness(model.prefs.brightness);
    bool heap=heap_caps_check_integrity_all(false);
    ESP_LOGI("qg_perf","done ok=%d heap=%d errors=%lu stack=%u",ok,heap,(unsigned long)(flush_errors-errors),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
    log_memory();
}
