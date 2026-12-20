// All LVGL and app callbacks run on the display task. IO belongs to qg_link.
static qg_pulse_t pulse;
static int64_t pulse_arrival,pulse_history_at;
static unsigned pulse_panel;
static bool pulse_asked,pulse_erase;
static void pulse_tap(int x,int y,int w,int h,int action)
{
    if(x>=0&&y>=0&&w>0&&h>0&&w<=W-x&&h<=H-44-y&&action>0&&action<1000)
        hit(x,y,w,h,NATIVE_KEY,action);
}
static void pulse_settings(void){pulse_panel=1;}
static void pulse_history_clear(void)
{
    memset(speed_history,255,sizeof speed_history);
    memset(cpu_history,255,sizeof cpu_history);
    pulse.speed_mean_x10=pulse.speed_peak_x10=QG_UNKNOWN;
    pulse.speed_count=0;pulse_history_at=0;
}
static void pulse_init_page(void)
{
    pulse_panel=0;pulse_asked=false;
    pulse.chart=pulse_chart;pulse.tap=pulse_tap;pulse.settings=pulse_settings;
    pulse.paired=qg_link_paired();pulse.wifi_enabled=qg_link_wifi();
    pulse.age_s=pulse_arrival?(now_ms-pulse_arrival)/1000:QG_UNKNOWN;
    if(pulse.age_s>=5)pulse.link=0;
}
static void pulse_record(const qg_sample_t *sample)
{
    const qg_task_t *t=&sample->task[0],*old=&pulse.data.task[0];
    bool changed=old->id!=t->id || old->speed_kind!=t->speed_kind || (sample->flags&2);
    if(changed || (pulse_arrival && now_ms-pulse_arrival>5000)){
        memset(speed_history,255,sizeof speed_history);
        pulse.speed_count=0;
        pulse.speed_mean_x10=pulse.speed_peak_x10=QG_UNKNOWN;
    }
    bool tick=now_ms-pulse_history_at>=850 || !pulse_history_at || changed;
    if(tick){
        memmove(cpu_history,cpu_history+1,59*sizeof(*cpu_history));
        cpu_history[59]=sample->cpu<=100?sample->cpu:QG_UNKNOWN;
        pulse_history_at=now_ms;
    }
    if(t->speed_kind==3 ? (changed || t->stamp!=old->stamp || t->output_tokens!=old->output_tokens) : tick){
            memmove(speed_history,speed_history+1,29*sizeof(*speed_history));
            bool rate=t->id && !(sample->flags&2) && (t->speed_kind==1||t->speed_kind==3) &&
                t->speed_x10<10000000 && (t->state==1||t->state==7||t->state==9);
            speed_history[29]=rate?t->speed_x10:QG_UNKNOWN;
        uint32_t sum=0,peak=0,n=0;
        for(unsigned i=0;i<30;i++)if(speed_history[i]!=QG_UNKNOWN){
            uint32_t v=speed_history[i];sum+=v;n++;if(v>peak)peak=v;
        }
        pulse.speed_count=n;pulse.speed_peak_x10=n?peak:QG_UNKNOWN;
        pulse.speed_mean_x10=n?(sum+n/2)/n:QG_UNKNOWN;
    }
    pulse.data=*sample;pulse_arrival=now_ms;pulse.age_s=0;
}
static void pulse_clear_widgets(void)
{
    for(unsigned i=0;i<WIDGET_LIMIT;i++)if(widgets[i].obj)lv_obj_delete(widgets[i].obj);
    memset(widgets,0,sizeof widgets);
}
static void pulse_connection(int key)
{
    bool asking=qg_link_pending();
    if(key==1001){qg_link_action(LINK_APPROVE);pulse_panel=1;}
    if(key==1002){qg_link_action(LINK_CANCEL);pulse_panel=1;}
    if(key==1003)qg_link_action(LINK_TOGGLE);
    if(key==1004)pulse_panel=2;
    if(key==1005){qg_link_action(LINK_FORGET);pulse_panel=1;}
    if(key==1006)pulse_panel=1;
    if(key==1007&&!asking)pulse_panel=0;
    if(!pulse_panel)return;
    app_text(18,13,W-36,18,0,WHITE,"栖光伴侣");
    app_box(13,50,W-26,H-104,18,PANEL);
    char text[64];
    const char *title=asking?"允许这台 Mac 配对？":pulse_panel==2?"解除配对？":pulse.paired?"已配对":"等待 USB 配对";
    app_text(20,65,W-40,24,1,WHITE,title);
    if(asking||pulse_panel==2){
        app_text(22,112,W-44,14,1,DIM,asking?"仅在你发起连接时允许":"同步将停止，本机将删除配对密钥");
        app_button(25,H-122,(W-58)/2,48,15,asking?1002:1006,SOFT,WHITE,18,"取消");
        app_button((W+8)/2,H-122,(W-58)/2,48,15,asking?1001:1005,ACCENT,WHITE,18,asking?"允许":"解除配对");
    }else{
        if(pulse.paired){
            snprintf(text,sizeof text,"Wi-Fi   %s",pulse.ipv4[0]?pulse.ipv4:"未连接");
            app_text(23,105,W-46,14,1,DIM,text);
            app_button(26,136,W-52,48,14,1003,pulse.wifi_enabled?0x185650:SOFT,WHITE,18,
                pulse.wifi_enabled?"局域网同步    已开启":"局域网同步    已关闭");
            app_button(26,H-119,(W-62)/2,46,15,1004,SOFT,CORAL,14,"解除配对");
        }else{
            app_text(24,113,W-48,14,1,DIM,"用数据线连接 Mac，打开栖光伴侣");
            app_text(24,145,W-48,14,1,DIM,"在菜单栏选择 USB 配对");
        }
        app_button(W/2+5,H-119,(W-62)/2,46,15,1007,ACCENT,WHITE,18,"返回");
    }
}
static void pulse_time(void)
{
    time_t ts=time(NULL);
    pulse.unix_s=ts>1577836800?(uint32_t)ts:0;
    if(pulse.unix_s){
        struct tm utc;
        gmtime_r(&ts,&utc);utc.tm_isdst=-1;
        pulse.tz_minutes=(int32_t)(ts-mktime(&utc))/60;
    }
    snprintf(pulse.ipv4,sizeof pulse.ipv4,"%s",net.connected?net.ip:"");
}
