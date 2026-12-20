// The display task owns the state. Never wait on the Mac, network, or TF card here.
#include "assets/sundial.h"
LV_FONT_DECLARE(qg_90)
LV_FONT_DECLARE(qg_124)
EMBED(sundial);
enum { SD_MINT=0x75E8D0, SD_GOLD=0xFFC385, SD_BLUE=0x90C0FF, SD_PINK=0xFAA4C0, SD_PURPLE=0xC6AFFF };
enum { SD_IDLE, SD_OPTIONS, SD_DECK, SD_NOTICES, SD_CLIPS, SD_CONNECTION, SD_CONFIRM, SD_DETAIL, SD_KEY_EDIT };
enum { SD_SMART=1, SD_POWER=2, SD_NIGHT=4, SD_PRIVACY=8, SD_QUIET=16 };
enum { SD_OPEN=100, SD_SCENE=120, SD_TOGGLE=140, SD_PROFILE=180, SD_READ=190, SD_PICK=200,
       SD_PIN_ITEM=210, SD_BACK=220, SD_NEXT_PAGE, SD_PREV_PAGE, SD_PHOTO_NEXT, SD_DO, SD_CANCEL,
       SD_READ_ALL, SD_CLEAR_ALL, SD_CONNECT, SD_MANUAL, SD_VOLUME_SET, SD_SEEK_SET, SD_EDIT_KEY,
       SD_KEY_LEFT, SD_KEY_RIGHT, SD_KEY_SAVE, SD_KEY_RESET, SD_CLEAR_NOTES, SD_PHOTO_OPEN };
enum { SD_COAST_VIEW, SD_FLIP_VIEW, SD_WEATHER_VIEW, SD_CODE_VIEW, SD_SONG_VIEW, SD_ALBUM_VIEW, SD_NET_VIEW, SD_LOW_VIEW, SD_COUNT };
static qg_link_state_t companion;
static int sd_view,sd_return,sd_scene,sd_profile,sd_confirm,sd_detail,sd_photo,sd_pending_id;
static int sd_rail_x,sd_rail_w,sd_slider_value=-1;
static uint8_t sd_prefs=SD_SMART|SD_POWER|SD_NIGHT|SD_PRIVACY,sd_pinned;
static uint32_t sd_wait,sd_last_notice,sd_net_rev,sd_photo_frame;
static int64_t sd_sent_ms,sd_clock_at,sd_photo_at,sd_link_poll;
static bool sd_auto_idle,sd_request_photo,sd_night_now;
static lv_obj_t *sd_progress,*sd_position,*sd_ack_mark,*sd_volume_fill,*sd_volume_thumb,*sd_volume_value;
static int64_t sd_success_until;
static int sd_key_index=-1,sd_key_choice;
static uint8_t sd_overrides[3][8];
static const uint8_t sd_defaults[3][8]={{1,3,2,4,5,6,7,8},{10,11,12,13,5,16,6,8},{21,17,18,19,23,20,13,8}};
typedef struct {uint32_t glyph,color;const char *title;} sd_key_t;
static const sd_key_t sd_keys[]={
    {SD_OFF,DIM,"不可用"},{SD_BOLT,SD_MINT,"进入工作"},{SD_TERM,SD_MINT,"终端"},
    {SD_CODE,SD_BLUE,"VS Code"},{SD_PLAY,SD_GOLD,"运行构建"},{SD_CAMERA,SD_PURPLE,"截取区域"},
    {SD_CLIP,SD_PINK,"剪贴板"},{SD_MOON,SD_PURPLE,"专注模式"},{SD_LOCK,SD_GOLD,"锁定 Mac"},
    {SD_MUSIC,SD_PINK,"音乐"},{SD_PREV,SD_BLUE,"上一首"},{SD_PLAY,SD_MINT,"播放"},
    {SD_NEXT,SD_BLUE,"下一首"},{SD_MUTE,SD_GOLD,"静音"},{SD_MINUS,SD_BLUE,"降低音量"},
    {SD_PLUS,SD_MINT,"提高音量"},{SD_MONITOR,SD_PURPLE,"显示桌面"},{SD_MIC,SD_MINT,"麦克风"},
    {SD_VIDEO,SD_BLUE,"摄像头"},{SD_SHARE,SD_GOLD,"共享屏幕"},{SD_NOD,SD_PURPLE,"免打扰"},
    {SD_CALENDAR,SD_MINT,"加入会议"},{SD_MAIL,SD_PINK,"邮件"},{SD_EDIT,SD_GOLD,"备忘录"},
    {SD_MOON,SD_PURPLE,"显示器休眠"}
};
typedef struct {char title[60],detail[104],time[8];int icon,app;bool seen,remote;} sd_note_t;
static EXT_RAM_BSS_ATTR sd_note_t sd_notes[3];
static int sd_n;
static int widget_unread(void){
    int n=0;for(int i=0;i<sd_n;i++)n+=!sd_notes[i].seen;
    return n;
}
static bool sd_locked(void){return (companion.flags&QG_LOCKED)!=0;}
static bool sd_hidden(void){return sd_locked() && (sd_prefs&SD_PRIVACY);}
static int sd_key(int i){
    int k=sd_overrides[sd_profile][i];
    if(!k)k=companion.deck[sd_profile][i];
    return k>0&&k<=24?k:sd_defaults[sd_profile][i];
}
static void sd_time(char *str,size_t len){
    if(sys.rtc_valid)snprintf(str,len,"%02d:%02d",sys.local.tm_hour,sys.local.tm_min);
    else snprintf(str,len,"--:--");
}
static void sd_note(const char *title,const char *detail,int icon,int app,bool remote){
    if(page==SUN && sd_view==SD_DETAIL && sd_detail<2)sd_detail++;
    memmove(sd_notes+1,sd_notes,2*sizeof(*sd_notes));if(sd_n<3)sd_n++;
    sd_note_t *n=&sd_notes[0];
    *n=(sd_note_t){.icon=icon,.app=app,.remote=remote};
    sd_time(n->time,sizeof n->time);
    snprintf(n->title,sizeof n->title,"%s",title);
    snprintf(n->detail,sizeof n->detail,"%s",detail);
}
static lv_obj_t *sd_icon(lv_obj_t *p,int x,int y,int glyph,int color){
    static lv_image_dsc_t atlas[(SD_END-SD_SUN)/576];
    if(glyph<SD_SUN||glyph>=SD_END||(glyph-SD_SUN)%576)glyph=SD_OFF;
    lv_image_dsc_t *src=atlas+(glyph-SD_SUN)/576;
    if(!src->data)*src=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,
        .w=24,.h=24,.stride=24},.data_size=576,.data=sundial_start+glyph};
    lv_obj_t *obj=image(p,x,y,src);
    lv_obj_set_style_image_recolor(obj,col(color),0);
    return obj;
}
static lv_obj_t *sd_album(lv_obj_t *p,int x,int y,int side){
    static const lv_image_dsc_t cover={.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=176,.h=176,.stride=352},.data_size=176*176*2,.data=sundial_start+SD_ALBUM};
    lv_obj_t *clip=box(p,x,y,side,side,side>80?17:9,BG,255);
    lv_obj_set_style_clip_corner(clip,true,0);
    lv_obj_t *a=image(clip,0,0,&cover);
    if(side!=176){lv_image_set_pivot(a,0,0);lv_image_set_scale(a,(side*256+175)/176);}
    return clip;
}
static lv_obj_t *sd_text(lv_obj_t *p,int x,int y,int w,const lv_font_t *f,int c,const char *txt){
    lv_obj_t *a=left(p,x,y,w,f,c,txt);lv_label_set_long_mode(a,LV_LABEL_LONG_DOT);
    lv_obj_set_height(a,f->line_height+1);return a;
}
static void sd_tap(int x,int y,int w,int h,int arg){hit(x,y,w,h,SUN_ACT,arg);}
static void sd_hot(int x,int y,int icon,int c,int arg){
    sd_icon(root,x+9,y+9,icon,c);sd_tap(x,y,42,42,arg);
}
static const char *sd_channel(void){
    return !companion.link?"离线":sd_locked()?"锁定":companion.link==1?"USB":"Wi-Fi";
}
static void sd_init(void){
    uint8_t v;
    if(qg_option_get("sd_flags",&v)&&v<32)sd_prefs=v;
    if(qg_option_get("sd_scene",&v)&&v<SD_COUNT)sd_scene=sd_pinned=v;
    for(int i=0;i<24;i++){
        char key[10];snprintf(key,sizeof key,"deck%d",i);
        if(qg_option_get(key,&v)&&v<=24)sd_overrides[i/8][i%8]=v;
    }
}
static bool sd_night(void){
    return (sd_prefs&SD_NIGHT)&&sys.rtc_valid&&(sys.local.tm_hour>=22||sys.local.tm_hour<7);
}
static bool sd_codex_busy(void){
#ifdef QG_HOST_PULSE
    return !sd_locked()&&pulse.link&&pulse.data.task[0].id&&pulse.data.task[0].state==1;
#else
    return false;
#endif
}
static int sd_auto_scene(void){
    if(!(sd_prefs&SD_SMART))return sd_pinned;
    if(sd_night())return SD_LOW_VIEW;
    if(!sd_locked()&&companion.link&&(companion.flags&QG_PLAYING))return SD_SONG_VIEW;
    if(sd_codex_busy())return SD_CODE_VIEW;
    return SD_COAST_VIEW;
}
static int sd_light(void){
    if(sleeping)return 0;
    if(page!=SUN||sd_view!=SD_IDLE)return s->prefs.brightness;
    int max=sd_scene==SD_LOW_VIEW?clamp(s->prefs.brightness/4,3,6):sd_auto_idle?clamp(s->prefs.brightness/2,5,24):48;
    return clamp(s->prefs.brightness,1,max);
}
static void sd_lamp(void){platform.backlight(sd_light());}
static void sd_photo_release(void){
    if(sd_request_photo)qg_media_view(MEDIA_OFF,land(),0,0,0);
    sd_request_photo=false;
}
static void sd_photo_get(void){
    sd_photo_at=now_ms+30000;
    if(!media.count || !sys.sd_ok || !shell_installed(s,APP_PHOTOS))return;
    sd_photo%=media.count;sd_request_photo=true;
    qg_media_view(MEDIA_PHOTO,land(),sd_photo,W,H);
}
static void sd_select(int scene){
    sd_photo_release();sd_scene=scene;
    if(!(sd_prefs&SD_SMART)&&sd_pinned!=scene){
        sd_pinned=scene;qg_option_set("sd_scene",scene);
    }
    sd_night_now=sd_night();
    if(scene==SD_ALBUM_VIEW)sd_photo_get();
    sd_lamp();
}
static void sd_show(int view){
    int old=page==SUN?sd_view:-1;
    if(old==SD_IDLE&&view!=old)sd_photo_release();
    if(old!=SD_CONFIRM && old!=SD_DETAIL && old!=SD_KEY_EDIT)sd_return=old;
    sd_view=view;sd_slider_value=-1;
    if(view==SD_IDLE){
        if(old!=SD_OPTIONS&&old!=SD_CONNECTION)sd_scene=sd_auto_scene();
        sd_night_now=sd_night();
        if(sd_scene==SD_ALBUM_VIEW)sd_photo_get();
    }
    if(page!=SUN)go(SUN);else draw();
    sd_lamp();
}
static void sd_scene_open(int scene){
    sd_auto_idle=false;
    sd_show(SD_IDLE);
    sd_select(scene);draw();
}
static void sd_caption(const char *title,int icon){
    sd_icon(root,20,15,icon,SD_MINT);left(root,53,16,W-172,F14,WHITE,title);
}
static void sd_clock_face(int scene){
    static const char *weekday[]={"日","一","二","三","四","五","六"};
    char t[16],date[64];sd_time(t,sizeof t);
    if(sys.rtc_valid)snprintf(date,sizeof date,"%d月%d日   星期%s",sys.local.tm_mon+1,sys.local.tm_mday,weekday[clamp(sys.local.tm_wday,0,6)]);
    else strcpy(date,"时间待同步");
    if(scene==SD_FLIP_VIEW){
        left(root,21,16,175,F14,WHITE,date);
        char hh[3]={t[0],t[1],0};
        int w=land()?211:222,h=land()?197:174;
        for(int i=0;i<2;i++){
            int x=land()?22+i*224:49,y=land()?54:53+184*i;
            lv_obj_t *pad=box(root,x,y,w,h,20,0x29364C,255);
            mid(pad,0,(h-qg_124.line_height)/2-4,w,&qg_124,i?SD_MINT:WHITE,i?t+3:hh);
            box(pad,0,h/2,w,2,0,BG,255);
        }
    }else if(scene==SD_LOW_VIEW){
        int c=0xEA9870;
        box(root,0,0,W,H,0,0x110C12,255);
        mid(root,0,H/2-97,W,F18,c,date);
        mid(root,0,H/2-80,W,&qg_90,c,t);
        mid(root,0,H/2+47,W,F14,c,sys.external_power?"接电 · 夜间低亮":"电池 · 夜间低亮");
        sd_tap(20,70,W-40,H-130,SD_MANUAL);
    }else{
        static lv_image_dsc_t backdrop;
        backdrop=rgb_image((void*)(sundial_start+(land()?SD_COAST:SD_PORT)),W,H);
        image(root,0,0,&backdrop);
        int x=land()?24:20;
        left(root,x,43,218,F18,WHITE,date);
        hit(10,32,216,40,LAUNCH,APP_SCHEDULE);
        mid(root,x-7,85,236,&qg_90,0xFFFCF5,t);
        sd_tap(10,75,245,100,SD_SCENE+1);
        const qg_weather_t *w=&net.weather;
        char wx[64];
        if(w->valid)snprintf(wx,sizeof wx,"%d°   ·   %s%s",w->current,w->condition,w->cached?"  缓存":"");
        else snprintf(wx,sizeof wx,"%s",net.connected?"查看天气":"天气离线");
        if(!land())box(root,x-5,179,166,36,18,0x182845,150);
        wx_sprite(x,183,w->valid?wx_condition(w->condition,sys.local.tm_hour):WX_UNKNOWN);
        sd_text(root,x+39,185,182,F18,WHITE,wx);
        hit(10,177,211,42,LAUNCH,APP_WEATHER);
        int next=-1;
        for(int i=0;i<net.event_count;i++){
            qg_event_t *e=&net.events[i];
            if(!e->done&&(!sys.rtc_valid||atoi(e->time)*60+atoi(e->time+3)>=sys.local.tm_hour*60+sys.local.tm_min)){next=i;break;}
        }
        char event[120];
        if(sd_hidden())strcpy(event,"日程已隐藏");
        else if(next>=0)snprintf(event,sizeof event,"%s   %s",net.events[next].time,net.events[next].title);
        else if(s->focus_state==FOCUS_RUNNING)strcpy(event,"专注进行中");
        else strcpy(event,net.synced?"今日暂无待办":"打开日程");
        box(root,x,H-77,3,17,1,SD_GOLD,255);
        sd_text(root,x+12,H-80,W-x-55,F14,WHITE,event);
        if(!sd_hidden())hit(10,H-90,W-30,41,LAUNCH,next<0&&s->focus_state==FOCUS_RUNNING?APP_FOCUS:APP_SCHEDULE);
    }
}
static void sd_weather(void){
    const qg_weather_t *w=&net.weather;
    box(root,0,0,W,H,0,0x224776,255);
    sd_caption(w->city[0]?w->city:"天气",SD_SUN);
    int top=land()?56:106;
    if(!w->valid){mid(root,0,H/2-22,W,F18,WHITE,"暂无预报，点按查看天气");}
    else{
        char text[64];snprintf(text,sizeof text,"%d°",w->current);
        left(root,23,top,170,CLOCK,WHITE,text);
        wx_sprite(161,top+14,wx_condition(w->condition,sys.local.tm_hour));
        snprintf(text,sizeof text,"%s   %d° / %d°%s",w->condition,w->daily[0].low,w->daily[0].high,w->cached?"   缓存":"");
        left(root,25,top+62,W-40,F18,WHITE,text);
        int y=H-(land()?157:189),step=(W-32)/6;
        box(root,12,y,W-24,98,18,0x132D50,255);
        for(int i=0;i<6;i++){
            int cx=16+i*step;
            snprintf(text,sizeof text,"%.2s 时",w->hourly[i].time);
            mid(root,cx,y+9,step,F14,DIM,text);
            wx_sprite(cx+(step-32)/2,y+34,wx_condition(w->hourly[i].condition,atoi(w->hourly[i].time)));
            snprintf(text,sizeof text,"%d°",w->hourly[i].temp);
            mid(root,cx,y+70,step,F14,WHITE,text);
        }
    }
    hit(10,48,W-20,H-105,LAUNCH,APP_WEATHER);
}
