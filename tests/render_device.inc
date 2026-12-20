// Diagnostic build only. Same touch dispatcher, same display, no user content in logs.
static unsigned render_tap(int x,int y)
{
    ui_pointer(true,x,y,millis());
    lv_refr_now(display);
    int64_t t=esp_timer_get_time();
    ui_pointer(false,x,y,millis());
    lv_refr_now(display);
    return (unsigned)(esp_timer_get_time()-t);
}
static bool render_cycle(int n)
{
    unsigned a=render_tap(34,298);
    if(strcmp(ui_page(),"library"))return false;
    unsigned b=render_tap(240,305);
    if(strcmp(ui_page(),"home"))return false;
    unsigned c=render_tap(440,298);
    if(strcmp(ui_page(),"tasks"))return false;
    int64_t prep=esp_timer_get_time();
    ui_render_idle();
    unsigned prep_us=(unsigned)(esp_timer_get_time()-prep);
    unsigned frame[10];
    uint32_t first=flushes;
    ui_pointer(true,230,161,millis());
    for(int i=0;i<10;i++){
        int dx=18*(i<6?i+1:11-i);
        uint32_t before=flushes;
        int64_t t=esp_timer_get_time();
        ui_pointer(true,230-dx,161,millis());
        lv_refr_now(display);
        frame[i]=(unsigned)(esp_timer_get_time()-t);
        if(flushes==before)return false;
    }
    unsigned count=flushes-first;
    int64_t t=esp_timer_get_time();
    ui_pointer(false,194,161,millis());
    lv_refr_now(display);
    unsigned settle=(unsigned)(esp_timer_get_time()-t);
    unsigned d=render_tap(240,305);
    if(strcmp(ui_page(),"home"))return false;
    ESP_LOGI("qg_render","row %d %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
        n,a,b,c,d,settle,count,heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL),frame[0],frame[1],frame[2],frame[3],frame[4],
        frame[5],frame[6],frame[7],frame[8],frame[9]);
    ESP_LOGI("qg_render","prep %d %u",n,prep_us);
    vTaskDelay(pdMS_TO_TICKS(20));
    return true;
}
static void render_benchmark(void)
{
    if(!model.prefs.landscape || strcmp(ui_page(),"home") || model.recent_count)return;
    shell_model_t saved=model;
    uint32_t errors=flush_errors;
    ESP_LOGI("qg_render","start");
    board_brightness(0);
    bool ok=shell_open(&model,APP_FOCUS) && shell_open(&model,APP_SETTINGS);
    for(int n=0;ok && n<12;n++)ok=render_cycle(n);
    model=saved;
    if(strcmp(ui_page(),"home"))render_tap(240,305);
    board_brightness(model.prefs.brightness);
    ESP_LOGI("qg_render","done ok=%d errors=%u heap=%d stack=%u",ok,(unsigned)(flush_errors-errors),
        heap_caps_check_integrity_all(false),(unsigned)uxTaskGetStackHighWaterMark(NULL));
}
