// Requires the diagnostic firmware and a local USB command. No persistent setting changes.
extern void ui_sd_test(int cmd), pulse_test_exit(void);
static bool pulse_launch(unsigned id);
extern const char *pulse_test_result(void);
extern int board_pwm_test(void);
extern int board_pwm_sent(void);
extern unsigned qg_test_packets(void);
extern int ui_sd_layout(void);
static struct {
    unsigned cmd,loops,flush,errors,idle,packets,swipes;
    int64_t settle,start;
} sd_test;
static void sd_test_power(void){
    if(!sd_test.cmd || millis()<sd_test.settle)return;
    if(!sd_test.start){
        sd_test.start=esp_timer_get_time();
        sd_test.flush=flushes;sd_test.errors=flush_errors;
        sd_test.packets=qg_test_packets();
#ifdef CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
        sd_test.idle=ulTaskGetIdleRunTimeCounter();
#endif
    }
    sd_test.loops++;
    unsigned elapsed=esp_timer_get_time()-sd_test.start;
    // Keep the normal event loop running so network samples can be consumed
    // between swipes. Time release to the final display transfer, in both directions.
    if(sd_test.cmd==45 && sd_test.swipes<24 && elapsed>=sd_test.swipes*500000u){
        int n=sd_test.swipes++;
        bool left=n%4<2;
        int from=left?350:85,to=left?85:350;
        ui_pointer(true,from,132,millis());
        ui_pointer(true,240,132,millis());
        lv_refr_now(display);
        int64_t t=esp_timer_get_time();
        ui_pointer(false,to,132,millis());
        lv_refr_now(display);
        ESP_LOGI("pulse","swipe=%d layout=%d us=%u",n,ui_sd_layout(),(unsigned)(esp_timer_get_time()-t));
    }
    if(elapsed<12000000)return;
    if(sd_test.cmd>=42)ESP_LOGI("pulse","data=%u packets=%u layout=%d",sd_test.cmd,qg_test_packets()-sd_test.packets,ui_sd_layout());
    unsigned idle=0;
#ifdef CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    idle=ulTaskGetIdleRunTimeCounter()-sd_test.idle;
#endif
    int readback=board_pwm_test();
    ESP_LOGI("pulse","power=%u us=%u idle=%u loops=%u strips=%u errors=%u vbus=%d pwm=%d read=%d page=%s",
        sd_test.cmd,elapsed,idle,sd_test.loops,(unsigned)flushes-sd_test.flush,(unsigned)flush_errors-sd_test.errors,
        state.external_power,board_pwm_sent(),readback,ui_page());
    sd_test.cmd=0;
}
static bool sd_test_command(unsigned cmd){
    if(cmd<30||cmd>45)return false;
    if(cmd==41){extern void ui_sd_results(void);ui_sd_results();return true;}
    sd_test=(typeof(sd_test)){0};
    pulse_test_exit();
    model.recent_count=0;
    if(cmd==38)return pulse_launch(APP_MAC_CONTROL);
    ui_sd_test(cmd);
    lv_refr_now(display);
    if(cmd<=33){
        ESP_LOGI("pulse","widget_layout=%u",cmd-30);
        render_benchmark();
        return !strcmp(ui_page(),"home");
    }
    if(cmd<=37 || cmd>=42){
        sd_test.cmd=cmd;sd_test.settle=millis()+2200;
    }else if(cmd==40){
        uint32_t before=flush_errors;
        bool ok=true;
        for(int k=0;k<2;k++){
            model.prefs.landscape=!k;
            if(!rotate(!k))return false;
            int w=k?320:480,h=k?480:320;
            ui_sd_test(39);lv_refr_now(display);
            render_tap(w-24,22);render_tap(34,20);
            if(!pulse_launch(APP_MAC_CONTROL))return false;
            ok=ok&&!strcmp(pulse_test_result(),"CONTROL");
            render_tap(w/2,22);render_tap(w-32,23);
            ok=ok&&!strcmp(ui_page(),"keys");
            ui_button(QG_BTN_BOOT_DOUBLE,millis());
            ok=ok&&!strcmp(ui_page(),"tasks");
            ui_button(QG_BTN_BOOT_CLICK,millis());
            ok=ok&&!strcmp(ui_page(),"home");
            render_tap(w-77,21);ok=ok&&!strcmp(ui_page(),"notices");
            render_tap(28,22);
            render_tap(13+(w-26)*9/10,h-63);
            ok=ok&&!strcmp(ui_page(),"standby");
            for(int scene=0;scene<8;scene++)render_tap(w/2,h-33);
            render_tap(w-38,h-23);ok=ok&&!strcmp(ui_page(),"idle-settings");
            render_tap(29,22);render_tap(w/2,h-11);
            ok=ok&&!strcmp(ui_page(),"home");
            ESP_LOGI("pulse","ui width=%d ok=%d errors=%u",w,ok,(unsigned)flush_errors-before);
        }
        model.prefs.landscape=1;rotate(true);ui_sd_test(39);lv_refr_now(display);
        return ok&&before==flush_errors&&heap_caps_check_integrity_all(false);
    }
    return true;
}
