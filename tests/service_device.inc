// Test artifact only: never install the probe in NVS or overwrite a card file.
#include <errno.h>
#include <sys/stat.h>
extern const uint8_t demo_start[] asm("_binary_12_qapp_start");
extern const uint8_t demo_end[] asm("_binary_12_qapp_end");
void ui_service_test_open(void);
const char *ui_service_test_result(void);
void ui_service_test_close(void);
void ui_compat_open(void);
void ui_compat_close(void);

static bool probe_compat(void)
{
    if(!shell_installed(&model,11) || model.prefs.hidden_mask&QG_APP_BIT(11))return false;
    ui_compat_open();
    sd_report_t r;
    if(xQueueReceive(sd_result,&r,pdMS_TO_TICKS(3000))!=pdTRUE || !r.job.launch)return false;
    state.sd_checked=true;
    ui_launch_result(11,r.success);
    lv_refr_now(display);
    if(strcmp(ui_page(),"native"))return false;
    render_tap(221,190);render_tap(293,190);render_tap(437,190);
    render_tap(365,190);render_tap(221,136);render_tap(437,243);
    bool ok=!strcmp(ui_service_test_result(),"46");
    ui_compat_close();
    lv_refr_now(display);
    return ok && !qg_native_span();
}
static bool probe_action(int x,int y,const char *expected)
{
    int64_t t=millis();
    render_tap(x,y);
    unsigned updates=0;
    while(!strcmp(ui_service_test_result(),"BUSY") && millis()-t<22000){
        ui_update(&state,millis());
        lv_timer_handler();
        ++updates;vTaskDelay(pdMS_TO_TICKS(8));
    }
    lv_refr_now(display);
    bool ok=!strcmp(ui_service_test_result(),expected);
    ESP_LOGI("qg_svctest","%s pass=%d ms=%lld ticks=%u",expected,ok,(long long)(millis()-t),updates);
    return ok;
}
static bool probe_services(void)
{
    const char *file=QG_TF_BASE "/QGApps/V1/qg09-probe.tmp";
    const size_t n=demo_end-demo_start;
    struct stat st;
    if(!state.sd_ok || shell_installed(&model,12) ||
       ((qg_available.mask|qg_available.rejected)&QG_APP_BIT(12)) ||
       stat(QG_TF_BASE "/QGData/12",&st)==0 || errno!=ENOENT)return false;
    int fd=open(file,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0)return false;
    bool ok=write(fd,demo_start,n)==(ssize_t)n && !fsync(fd);
    if(close(fd))ok=false;
    qg_native_info_t info;
    bool loaded=ok && qg_native_probe(file,12,&info) && qg_native_load(file,12,info.digest);
    bool clean=!unlink(file);
    ESP_LOGI("qg_svctest","package=%d bytes=%u cleaned=%d",loaded,(unsigned)n,clean);
    if(!loaded)return false;
    qg_package_t old=qg_installed.item[12];
    qg_installed.item[12]=(qg_package_t){.abi=1,.id=12,.route=QG_NATIVE_ROUTE};
    memcpy(qg_installed.item[12].name,info.name,sizeof old.name);
    qg_installed.mask|=QG_APP_BIT(12);
    shell_deploy(&model,12,true);
    ui_service_test_open();
    lv_refr_now(display);
    bool ready=!strcmp(ui_page(),"native") && !strcmp(ui_service_test_result(),"READY");
    bool status=ready && probe_action(420,30,"INFO_OK");
    bool storage=ready && probe_action(356,240,"TF_OK");
    bool net=ready && probe_action(124,240,"HTTP_OK");
    if(!net && ready && !strcmp(ui_service_test_result(),"HTTP_ERROR")){
        vTaskDelay(pdMS_TO_TICKS(500));
        net=probe_action(124,240,"HTTP_OK");
    }
    ui_service_test_close();
    qg_installed.item[12]=old;qg_installed.mask&=~QG_APP_BIT(12);
    lv_refr_now(display);
    if(!qg_services_sd_busy() && rmdir(QG_TF_BASE "/QGData/12") && errno!=ENOENT)clean=false;
    ESP_LOGI("qg_svctest","ready=%d info=%d tf=%d http=%d cleanup=%d",ready,status,storage,net,clean);
    return status && storage && net && clean && !qg_native_span();
}
static void service_benchmark(void)
{
    if(!model.prefs.landscape || strcmp(ui_page(),"home") || model.recent_count)return;
    shell_model_t saved=model;
    board_brightness(0);
    ui_update(&state,millis());
    bool compat=probe_compat();
    model=saved;
    bool services=probe_services();
    model=saved;
    board_brightness(model.prefs.brightness);
    ESP_LOGI("qg_svctest","done compat=%d services=%d heap=%d errors=%lu stack=%u",
        compat,services,heap_caps_check_integrity_all(false),(unsigned long)flush_errors,
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
