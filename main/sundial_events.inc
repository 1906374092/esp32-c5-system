static void widget_route(int kind)
{
    sd_auto_idle=false;
    switch(kind){
        case WG_IDLE:sd_show(SD_IDLE);break;
        case WG_DECK:sd_show(SD_DECK);break;
        case WG_CLIP:sd_show(SD_CLIPS);break;
        case WG_MUSIC:sd_scene_open(SD_SONG_VIEW);break;
        case WG_NOTICES:sd_show(SD_NOTICES);break;
        case WG_SERVER:sd_scene_open(SD_NET_VIEW);break;
        case WG_BATTERY:sd_show(SD_CONNECTION);break;
    }
}
static void sd_back(void){
    int prev=sd_return;
    if(sd_view==SD_KEY_EDIT&&sd_key_index>=0){sd_key_index=-1;draw();return;}
    if(sd_view==SD_OPTIONS)prev=SD_IDLE;
    if(sd_view==SD_KEY_EDIT)prev=SD_DECK;
    if(sd_view==SD_CLIPS&&prev!=SD_DECK)prev=-1;
    if(sd_view==SD_NOTICES||sd_view==SD_DECK||sd_view==SD_IDLE||prev<0||prev==sd_view){go(HOME);return;}
    sd_show(prev);sd_return=-1;
}
static void sd_send(int id,uint32_t arg){
    if(!companion.link){message("请连接 Mac 上的栖光伴侣");return;}
    if(sd_locked()){message("请先解锁 Mac");return;}
    if(!(companion.flags&QG_CONTROL)){message("请在伴侣中允许快捷控制");return;}
    if(sd_wait){message("等待上次指令回执");return;}
    sd_wait=qg_link_send(id,arg);
    if(!sd_wait){message("暂不可用，请检查连接与权限");return;}
    sd_sent_ms=now_ms;sd_pending_id=id;notice=NULL;sd_link_poll=0;
    if(sd_ack_mark&&page==SUN&&sd_view==SD_DECK){
        lv_obj_set_hidden(sd_ack_mark,true);sd_success_until=0;
    }
}
static void sd_step(int step){
    if(sd_view==SD_IDLE)sd_select((sd_scene+SD_COUNT+step)%SD_COUNT);
    else if(sd_view==SD_DECK)sd_profile=(sd_profile+3+step)%3;
    else if(sd_view==SD_KEY_EDIT&&sd_key_index>=0)sd_key_choice=(sd_key_choice+23+step)%24+1;
    else {if(step<0)sd_back();return;}
    draw();
}
static void sd_action(int key){
    if(key>=SD_OPEN&&key<SD_OPEN+9){sd_show(key-SD_OPEN);return;}
    if(key>=SD_SCENE&&key<SD_SCENE+SD_COUNT){sd_select(key-SD_SCENE);draw();return;}
    if(key>SD_TOGGLE&&key<=SD_TOGGLE+SD_QUIET){
        unsigned bit=key-SD_TOGGLE;
        sd_prefs^=bit;
        if(!qg_option_set("sd_flags",sd_prefs)){sd_prefs^=bit;message("设置保存失败");return;}
        if(bit==SD_SMART && !(sd_prefs&SD_SMART)){
            sd_pinned=sd_scene;qg_option_set("sd_scene",sd_pinned);
        }
        if((bit==SD_SMART||bit==SD_NIGHT)&&(sd_prefs&SD_SMART))sd_select(sd_auto_scene());
        draw();return;
    }
    if(key>=SD_PROFILE&&key<SD_PROFILE+3){sd_profile=key-SD_PROFILE;draw();return;}
    if(key>=SD_PICK&&key<SD_PICK+3){sd_send(QG_CMD_CLIP,key-SD_PICK);return;}
    if(key>=SD_PIN_ITEM&&key<SD_PIN_ITEM+3){sd_send(QG_CMD_PIN,key-SD_PIN_ITEM);return;}
    if(key>=SD_READ&&key<SD_READ+sd_n){
        sd_detail=key-SD_READ;
        if(sd_hidden()){message("请先解锁 Mac");return;}
        sd_notes[sd_detail].seen=true;sd_show(SD_DETAIL);return;
    }
    if(key>=300&&key<=307){sd_key_index=key-300;sd_key_choice=sd_key(sd_key_index);draw();return;}
    switch(key){
    case SD_EDIT_KEY:sd_key_index=-1;sd_show(SD_KEY_EDIT);return;
    case SD_KEY_LEFT:case SD_KEY_RIGHT:sd_step(key==SD_KEY_LEFT?-1:1);return;
    case SD_KEY_RESET:case SD_KEY_SAVE:{
        char k[12];snprintf(k,sizeof k,"deck%d",sd_profile*8+sd_key_index);
        uint8_t value=key==SD_KEY_RESET?0:sd_key_choice;
        if(!qg_option_set(k,value)){message("保存失败");return;}
        sd_overrides[sd_profile][sd_key_index]=value;sd_key_index=-1;draw();return;
    }
    case SD_BACK:case SD_CANCEL:sd_back();return;
    case SD_MANUAL:
        if(sd_view==SD_IDLE)go(HOME);
        else {origin=HOME;go(SETTINGS);}
        return;
    case SD_DO:
        if(sd_view==SD_DETAIL){int app=sd_notes[sd_detail].app;if(app)open_app(app);else sd_back();return;}
        if(sd_confirm==SD_CLEAR_NOTES){sd_n=0;memset(sd_notes,0,sizeof sd_notes);sd_back();return;}
        sd_back();sd_send(sd_confirm,0);return;
    case SD_CONNECT:open_app(13);return;
    case SD_NEXT_PAGE:sd_step(1);return;
    case SD_PHOTO_NEXT:sd_photo++;sd_photo_get();draw();return;
    case SD_PHOTO_OPEN:open_app(APP_PHOTOS);return;
    case SD_READ_ALL:for(int i=0;i<sd_n;i++)sd_notes[i].seen=true;draw();return;
    case QG_CMD_BOARD:sd_show(SD_CLIPS);return;
    case QG_CMD_MEDIA:sd_scene_open(SD_SONG_VIEW);return;
    case QG_CMD_WORK:case QG_CMD_LOCK:case QG_CMD_BUILD:case QG_CMD_CLEAR:
    case QG_CMD_SLEEP:case QG_CMD_SHARE:case SD_CLEAR_NOTES:
        sd_confirm=key;sd_show(SD_CONFIRM);return;
    default:if(key>0&&key<=24)sd_send(key,0);return;
    }
}
static void sd_slide(int x,bool done){
    int max=active.arg==SD_SEEK_SET?(int)companion.dur:100;
    int value=(int)((int64_t)clamp(x-sd_rail_x,0,sd_rail_w)*max/sd_rail_w);
    if(!done){
        if(sd_slider_value!=value){
            sd_slider_value=value;
            if(active.arg==SD_SEEK_SET)sd_progress_update();
            else if(sd_volume_fill&&sd_volume_thumb){
                int fill=sd_rail_w*value/100;
                lv_obj_set_width(sd_volume_fill,fill);
                lv_obj_set_x(sd_volume_thumb,sd_rail_x+fill-5);
                lv_label_set_text_fmt(sd_volume_value,"%d",value);
            }
        }
    }else{
        sd_slider_value=-1;sd_send(active.arg==SD_SEEK_SET?QG_CMD_SEEK:QG_CMD_VOLUME,value);
    }
}
static bool sd_range(void){
    return active.op==SUN_ACT&&(active.arg==SD_VOLUME_SET||active.arg==SD_SEEK_SET);
}
static void sd_privacy(void){
    // A lost session invalidates every remote item, including any open detail.
    if(page==SUN&&sd_view==SD_DETAIL&&(sd_hidden()||sd_notes[sd_detail].remote)){
        sd_view=SD_NOTICES;sd_return=-1;
    }
    for(int i=0;i<sd_n;){
        if(!sd_notes[i].remote){i++;continue;}
        if(sd_detail>i)sd_detail--;
        --sd_n;memmove(sd_notes+i,sd_notes+i+1,(sd_n-i)*sizeof(*sd_notes));
        memset(sd_notes+sd_n,0,sizeof(*sd_notes));
    }
}
#ifdef QG_PULSE_TEST
#include "esp_timer.h"
static EXT_RAM_BSS_ATTR struct {uint32_t seq,us;} sd_marks[240];
static unsigned sd_mark_count;
static int64_t sd_start;
bool ui_sd_probe(unsigned id){
    if(page!=SUN||sd_view!=SD_DECK||sd_wait||!companion.link||!(companion.flags&2048))return false;
    sd_start=esp_timer_get_time();
    sd_send(id,0);
    return sd_wait!=0;
}
static void sd_bench_finish(void){
    if(sd_pending_id!=QG_CMD_PROBE&&sd_pending_id!=QG_CMD_PING)return;
    lv_obj_invalidate(sd_ack_mark);
    lv_refr_now(lv_display_get_default());
    if(sd_mark_count<sizeof(sd_marks)/sizeof(sd_marks[0])){
        sd_marks[sd_mark_count].seq=companion.ack_seq;
        sd_marks[sd_mark_count++].us=(uint32_t)(esp_timer_get_time()-sd_start);
    }
}
void ui_sd_results(void){
    for(unsigned i=0;i<sd_mark_count;i++){
        ESP_LOGI("pulse","visible=%lu us=%lu",(unsigned long)sd_marks[i].seq,(unsigned long)sd_marks[i].us);
    }
    sd_mark_count=0;
}
#endif
static void sd_agenda(void){
    static int last_day,last_minute=-1;
    if(!sys.rtc_valid||!net.event_count)return;
    int day=sys.local.tm_year*512+sys.local.tm_mon*32+sys.local.tm_mday;
    int minute=sys.local.tm_hour*60+sys.local.tm_min;
    if(day==last_day&&minute==last_minute)return;
    last_day=day;last_minute=minute;
    char t[12];sd_time(t,sizeof t);
    char date[16];strftime(date,sizeof date,"%Y-%m-%d",&sys.local);
    for(int i=0;i<net.event_count;i++){
        const qg_event_t *e=net.events+i;
        if(e->done||strcmp(t,e->time)||strcmp(date,e->date))continue;
        sd_note("日程提醒",e->title,SD_CALENDAR,APP_SCHEDULE,false);
        if(page==SUN&&sd_view==SD_NOTICES&&!sleeping)draw();
        else if(!sleeping&&page==HOME&&!widget_editing&&!(sd_prefs&SD_QUIET))message("有新的日程提醒");
    }
}
static void sd_poll(bool clock_changed){
    if(pressed)return;
    sd_agenda();
    if(sleeping)return;
    bool paint=false;
    if(page==SUN&&sd_ack_mark&&sd_success_until&&now_ms>=sd_success_until){
        lv_obj_set_hidden(sd_ack_mark,true);sd_success_until=0;
    }
    if(now_ms>=sd_link_poll){
        sd_link_poll=now_ms+(sd_wait?12:page==SUN&&sd_view!=SD_IDLE?75:260);
        uint32_t old=companion.flags,rev=companion.revision;
        int link=companion.link,profile=companion.profile;
        static EXT_RAM_BSS_ATTR qg_link_state_t previous;
        previous=companion;
        qg_link_state(&companion);
        bool change=link!=companion.link||old!=companion.flags||rev!=companion.revision;
        if(change&&page==SUN&&sd_view==SD_DECK){
            previous.revision=companion.revision;previous.pos=companion.pos;
            previous.ack_seq=companion.ack_seq;previous.ack_id=companion.ack_id;
            previous.ack_us=companion.ack_us;previous.ack_status=companion.ack_status;
            change=memcmp(&previous,&companion,sizeof companion)!=0;
        }
        memset(&previous,0,sizeof previous);
        if(change&&(!companion.link||sd_locked()||!(companion.flags&QG_NOTIFY))){
            bool close=page==SUN&&sd_view==SD_DETAIL;
            sd_privacy();
            if(close&&sd_view!=SD_DETAIL)paint=true;
        }
        if((companion.flags&QG_FOLLOW)&&companion.profile<3&&
            (!link||profile!=companion.profile||!(old&QG_FOLLOW))&&!(page==SUN&&sd_view==SD_KEY_EDIT))
            sd_profile=companion.profile;
        if(companion.notice_seq&&companion.notice_seq!=sd_last_notice&&companion.notice[0]&&
           (companion.flags&QG_NOTIFY)&&!sd_locked()){
            sd_last_notice=companion.notice_seq;
            sd_note("Mac 伴侣",companion.notice,SD_CODE,14,true);
            if(!(sd_prefs&SD_QUIET)&&page==HOME&&!widget_editing)message("收到新的任务通知");
        }
        if(sd_wait&&(companion.ack_seq==sd_wait||now_ms-sd_sent_ms>3100)){
            int status=companion.ack_seq==sd_wait?companion.ack_status:QG_ACK_TIMEOUT;
            static const char *messages[]={"Mac 已执行","控制权限未开启","Mac 已锁定","操作不可用","操作未完成","指令超时"};
            sd_wait=0;
            if(page==SUN){
                if(status==QG_ACK_OK&&sd_pending_id==QG_CMD_WORK){shell_focus_select(s,25);shell_focus_start(s,now_ms);}
                if(status)message(messages[clamp(status,0,5)]);
                else if(sd_view==SD_DECK&&sd_ack_mark){
                    sd_success_until=now_ms+780;
                    lv_obj_set_hidden(sd_ack_mark,false);
#ifdef QG_PULSE_TEST
                    sd_bench_finish();
#endif
                }else if(sd_view==SD_CLIPS)message("Mac 已执行");
            }
        }
        if(page==SUN){
            if(sd_view==SD_IDLE){
                static bool prev_busy;
                bool busy=sd_codex_busy();
                if((sd_prefs&SD_SMART)&&(sd_night()!=sd_night_now||prev_busy!=busy||((old^companion.flags)&(QG_PLAYING|QG_LOCKED)))){
                    int dest=sd_auto_scene();
                    if(sd_scene!=dest){sd_select(dest);paint=true;}
                }
                prev_busy=busy;
                if((old^companion.flags)&QG_LOCKED)paint=true;
                if((sd_scene==SD_SONG_VIEW||sd_scene==SD_NET_VIEW)&&change)paint=true;
            }else if(change&&(sd_view==SD_DECK||sd_view==SD_NOTICES||sd_view==SD_CLIPS||sd_view==SD_CONNECTION))paint=true;
        }
    }
    if(page==SUN&&sd_view==SD_IDLE){
        if(clock_changed||sd_net_rev!=net.revision)paint=true;
        sd_net_rev=net.revision;
        if(sd_scene==SD_ALBUM_VIEW){
            if(sd_photo_frame!=media.frame)paint=true;
            if(now_ms>=sd_photo_at){sd_photo++;sd_photo_get();}
        }
        if(now_ms>=sd_clock_at){
            sd_clock_at=now_ms+1000;
            if(sd_scene==SD_SONG_VIEW&&(companion.flags&QG_PLAYING))sd_progress_update();
#ifdef QG_HOST_PULSE
            static int64_t last;
            if(sd_scene==SD_CODE_VIEW&&pulse_arrival!=last){last=pulse_arrival;paint=true;}
#endif
        }
    }
    if(paint)draw();
}
unsigned ui_poll_ms(void){
    if(pressed||sd_wait)return 10;
    if(sleeping)return 65;
    return page==SUN&&sd_view==SD_IDLE?44:10;
}
