// Opt-in only. All management commands go through the normal HTTP handlers.
#include "wire_probe.inc"
void ui_wire_test_open(void);
void ui_wire_test_leave(void);
void ui_wire_test_launch(void);
void ui_wire_test_close(void);
bool ui_wire_demo_ready(void);
static EXT_RAM_BSS_ATTR qg_net_state_t wt;
static char wt_ip[16];
static unsigned wt_pin;
static int wt_result;
static void wire_worker(void *param)
{
    bool ok;
    if(!param){
        vTaskDelay(pdMS_TO_TICKS(6500)); // allow an external read-only page check
        ok=wire_probe(wt_ip,wt_pin);
    }else{
        wire_probe_t *w=heap_caps_calloc(1,sizeof *w,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        ok=false;
        if(w){
            w->ip="192.168.4.1";
            ok=wp_step("setup_api",wp_request(w,"/api",NULL,NULL,0)) &&
               wp_step("setup_status",wp_request(w,"/status",NULL,NULL,0)) &&
               wp_step("hotspot_pair",wp_pair(w,0)) &&
               wp_step("hotspot_catalog",wp_state(w,2,true,0));
            free(w);
        }
    }
    ESP_LOGI("qg_wiretest","worker_margin=%u",(unsigned)uxTaskGetStackHighWaterMark(NULL));
    __atomic_store_n(&wt_result,ok?1:-1,__ATOMIC_RELEASE);
    vTaskDelete(NULL);
}
static bool wire_worker_start(bool ap)
{
    __atomic_store_n(&wt_result,0,__ATOMIC_RELEASE);
    return xTaskCreate(wire_worker,"wprobe",11264,(void*)(uintptr_t)ap,2,NULL)==pdPASS;
}
static void wire_test_tick(bool touched)
{
    static int step;
    static int64_t after,deadline=115000;
    static bool scanned;
    int64_t now=millis();
    if(step<0)return;
    if(touched || now>deadline || esp_reset_reason()==ESP_RST_PANIC || esp_reset_reason()==ESP_RST_TASK_WDT){
        ESP_LOGI("qg_wiretest","done cancelled step=%d",step);
        step=-1;return;
    }
    if(now<after)return;
    after=now+120;
    int result=__atomic_load_n(&wt_result,__ATOMIC_ACQUIRE);
    qg_net_snapshot(&wt);
    switch(step){
    case 0:
        if(now<22000 || !wt.connected || !state.sd_ok || !state.sd_checked)break;
        ui_wire_test_open();step=1;break;
    case 1:
        if(!wt.wireless || !wt.pair_code)break;
        snprintf(wt_ip,sizeof wt_ip,"%s",wt.ip);
        wt_pin=wt.pair_code;
        ESP_LOGI("qg_wiretest","endpoint=%s",wt_ip);
        if(!wire_worker_start(false))goto fail;
        step=2;break;
    case 2:
        if(result<0)goto fail;
        if(!result || !wt.portal)break;
        if(wt.scanning)scanned=true;
        if(wt.scanning || (!scanned && !wt.scan_count))break;
        ESP_LOGI("qg_wiretest","hotspot scan=%u",(unsigned)wt.scan_count);
        if(!wire_worker_start(true))goto fail;
        step=3;break;
    case 3:
        if(!result)break;
        if(result<0)goto fail;
        ui_wire_test_leave();step=4;after=now+1400;break;
    case 4:
        if(!wt.connected || wt.portal || wt.wireless || qg_wire_locked())break;
        ESP_LOGI("qg_wiretest","reconnected=1");
        ui_wire_test_launch();step=5;after=now+1200;break;
    case 5:
        if(!ui_wire_demo_ready())break;
        ESP_LOGI("qg_wiretest","launch_v2 pass=1");
        ui_wire_test_close();
        ESP_LOGI("qg_wiretest","done pass=1 flush_errors=%u",(unsigned)flush_errors);
        step=-1;break;
    }
    return;
fail:
    ui_wire_test_leave();
    ESP_LOGI("qg_wiretest","done pass=0 step=%d",step);
    step=-1;
}
