/* Host-only deterministic fixtures for the same UI as the board. No networking,
 * capture, audio playback or files. Set QG_DEMO=1 to populate the apps. */
#ifdef ESP_PLATFORM
#error "Preview fixtures must never be linked into a device build"
#endif
#include "qg_net.h"
#include "qg_audio.h"
#include "qg_ble.h"
#include "qg_media.h"
#include "shell_ui.h"
#include "qg_link.h"
#include <stdlib.h>
#include <string.h>
bool qg_link_state(qg_link_state_t *out){
    *out=(qg_link_state_t){0};
    if(!getenv("QG_LINK_PREVIEW"))return false;
    out->flags=QG_CONTROL|QG_CLIPS|QG_NOTIFY;out->link=1;out->volume=56;
    strcpy(out->title,"Coastline");strcpy(out->artist,"Mira Lin");out->dur=223;out->pos=72;
    strcpy(out->clip[0],"栖光 · 桌面");out->revision=1;
    return true;
}
uint32_t qg_link_send(uint8_t id,uint32_t arg){(void)id;(void)arg;return 0;}
#include <stdio.h>

#define SET(dst,value) snprintf((dst),sizeof(dst),"%s",(value))
static bool demo,mounted=true;
static qg_net_state_t net;
static qg_ble_state_t bt;
static qg_audio_state_t audio;
static qg_media_state_t media;
static uint32_t wifi_scan,portal_start,bt_scan,talk_start,music_tick;
static const char *setup_test;
static unsigned setup_session;
static int pairing;
static struct {char key[24];uint8_t value;} options[16];

bool qg_option_get(const char *key,uint8_t *value)
{
    if(!key || !*key || !value) return false;
    for(unsigned i=0;i<16;i++) if(!strcmp(key,options[i].key)){*value=options[i].value;return true;}
    return false;
}
bool qg_option_set(const char *key,uint8_t value)
{
    if(!key || !*key || strlen(key)>=sizeof options[0].key) return false;
    for(unsigned i=0;i<16;i++) if(!options[i].key[0] || !strcmp(key,options[i].key)){
        SET(options[i].key,key);
        options[i].value=value;
        return true;
    }
    return false;
}

void qg_net_init(void)
{
    net=(qg_net_state_t){.revision=1,.enabled=true};
    if(!demo) return;
    net.synced=net.configured=net.connected=true;
    SET(net.ssid,"Studio Wi-Fi");
    SET(net.ip,"192.0.2.17");
    net.rssi=-53;
    net.event_count=4;
    net.events[0]=(qg_event_t){1,"2026-12-19","08:30","晨间散步",true};
    net.events[1]=(qg_event_t){2,"2026-12-19","10:00","确认设计方案",false};
    net.events[2]=(qg_event_t){3,"2026-12-19","14:30","给阳台的植物浇水",false};
    net.events[3]=(qg_event_t){4,"2026-12-19","19:00","整理旅行照片",false};
    net.weather=(qg_weather_t){
        .valid=true,.city="上海",.updated="2026-12-19 10:00",.condition="多云",.current=12,
        .hourly={{"10:00","多云",12},{"11:00","多云",13},{"12:00","晴",14},{"13:00","晴",15},
                 {"14:00","晴",16},{"15:00","晴",15},{"16:00","多云",14},{"17:00","阴",13}},
        .daily={{"12-19","多云",8,16},{"12-20","小雨",7,11},{"12-21","晴",6,14}}
    };
}
bool qg_net_snapshot(qg_net_state_t *out)
{
    if(!out || out->revision==net.revision) return false;
    *out=net;
    return true;
}
void qg_wifi_enable(bool on)
{
    net.portal=net.scanning=net.connecting=false;
    net.phase=QG_SETUP_READY;
    net.enabled=on;
    net.connected=on && net.configured;
    net.weather.cached=net.weather.valid && !net.connected;
    net.scan_count=0;
    net.rssi=net.connected?-53:0;
    SET(net.ip,net.connected?"192.0.2.17":"");
    net.error[0]=0;
    net.revision++;
    qg_audio_network(net.connected);
}
void qg_wifi_scan(void)
{
    if(net.enabled && !net.portal){net.scanning=true;net.scan_count=0;wifi_scan=lv_tick_get();}
    else SET(net.error,"请先打开 Wi-Fi");
    net.revision++;
}
void qg_wifi_reconnect(void)
{
    qg_wifi_enable(true);
    if(!net.configured) SET(net.error,"请先用手机配网");
}
void qg_wifi_forget(void)
{
    net.configured=false;
    net.ssid[0]=0;
    qg_wifi_enable(net.enabled);
}
void qg_wireless(bool open)
{
    net.wireless=open && net.connected;
    net.pair_code=net.wireless?123456:0;
    net.revision++;
}
void qg_portal(bool open)
{
    if(!open){
        net.phone_joined=net.portal=false;
        memset(net.ap_ssid,0,sizeof net.ap_ssid);
        memset(net.ap_key,0,sizeof net.ap_key);
        if(!net.connected) qg_wifi_enable(net.enabled);
        else net.revision++;
        return;
    }
    net.phone_joined=false;
    net.phase=QG_SETUP_READY;
    net.portal=true;
    portal_start=lv_tick_get();
    net.connected=net.scanning=false;
    net.weather.cached=net.weather.valid;
    net.error[0]=net.ip[0]=0;
    snprintf(net.ap_ssid,sizeof net.ap_ssid,"QiGuang-%06u",++setup_session);
    snprintf(net.ap_key,sizeof net.ap_key,"PREVIEWONLY%05u",setup_session%100000);
    net.revision++;
    qg_audio_network(false);
}
static void preview_setup(void)
{
    uint32_t age=lv_tick_elaps(portal_start);
    if(age>=600000){qg_portal(false);return;}
    if(!setup_test || age<800) return;
    if(!net.phone_joined){net.phone_joined=true;net.revision++;}
    if(age<1800) return;
    if(age>=5600 && net.connected){qg_portal(false);return;}
    // Simulate a corrected password and DHCP success on the same hotspot.
    qg_setup_phase_t phase=age<2800?QG_SETUP_CONNECTING:age<3800?QG_SETUP_FAILED:
        age<4800?QG_SETUP_CONNECTING:!strcmp(setup_test,"unsaved")?QG_SETUP_UNSAVED:QG_SETUP_CONNECTED;
    if(phase==net.phase) return;
    net.phase=phase;
    net.connecting=phase==QG_SETUP_CONNECTING;
    SET(net.error,phase==QG_SETUP_FAILED?"认证失败，请检查密码":"");
    if(phase==QG_SETUP_UNSAVED) SET(net.error,"网络可用，保存失败，请重试");
    if(phase==QG_SETUP_CONNECTED){
        net.connected=net.configured=true;
        SET(net.ssid,"Studio Wi-Fi");
        SET(net.ip,"192.0.2.17");
        net.rssi=-53;
    }
    net.revision++;
}
void qg_event_toggle(uint32_t id)
{
    for(int i=0;i<net.event_count;i++) if(net.events[i].id==id){
        net.events[i].done=!net.events[i].done;
        net.revision++;
    }
}
void qg_weather_refresh(void)
{
    SET(net.weather.error,!net.weather.city[0]?"请用手机设置城市":net.connected?"":"网络未连接");
    net.weather.cached=net.weather.valid && !net.connected;
    net.revision++;
}

void qg_ble_init(void)
{
    bt=(qg_ble_state_t){.revision=1,.status="蓝牙已关闭"};
    if(demo){
        bt.enabled=true;
        bt.peers[0]=(qg_peer_t){"Desk Button","02:00:00:00:00:01",-56,true,false};
        bt.count=1;
        SET(bt.status,"蓝牙已开启");
    }
}
bool qg_ble_snapshot(qg_ble_state_t *out)
{
    if(!out || out->revision==bt.revision) return false;
    *out=bt;
    return true;
}
bool qg_ble_request(qg_ble_cmd_t cmd,int i)
{
    if((cmd==BT_LINK || cmd==BT_FORGET) && (i<0 || i>=bt.count)) return false;
    if(cmd!=BT_ON && !bt.enabled) return false;
    bt.scanning=false;
    switch(cmd){
    case BT_ON:bt.enabled=true;SET(bt.status,"蓝牙已开启");break;
    case BT_OFF:case BT_DROP:
        if(cmd==BT_OFF) bt.enabled=false;
        bt.confirm=false;
        for(int j=0;j<bt.count;j++) bt.peers[j].linked=false;
        SET(bt.status,bt.enabled?"连接已断开":"蓝牙已关闭");break;
    case BT_SEARCH:bt.scanning=true;bt_scan=lv_tick_get();SET(bt.status,"正在扫描");break;
    case BT_CANCEL:SET(bt.status,"已停止扫描");break;
    case BT_LINK:
        pairing=i;
        bt.confirm=!bt.peers[i].bonded;
        bt.peers[i].linked=true;
        SET(bt.status,bt.confirm?"确认配对码 315628":"已连接");break;
    case BT_FORGET:bt.peers[i].bonded=bt.peers[i].linked=false;SET(bt.status,"已忘记设备");break;
    case BT_ACCEPT:case BT_REJECT:
        if(!bt.confirm) return false;
        bt.confirm=false;
        bt.peers[pairing].bonded=bt.peers[pairing].linked=cmd==BT_ACCEPT;
        SET(bt.status,cmd==BT_ACCEPT?"已连接":"已取消配对");break;
    }
    bt.revision++;
    return true;
}

static unsigned voice_base;
static bool voice_bound;
static void voice(qg_voice_state_t phase,const char *status)
{
    audio.voice=phase;
    SET(audio.status,status);
}
static void track(unsigned n)
{
    const char *names[]={"清晨 · Morning.mp3","潮汐.mp3","湖面上的月光.mp3"};
    audio.track=n;
    audio.progress=0;
    SET(audio.title,n?names[n-1]:"");
}
bool qg_audio_init(void)
{
    audio=(qg_audio_state_t){.audio_ready=true,.volume=55,.status="点按说话"};
    return qg_audio_command(QG_MUSIC_SCAN,0);
}
void qg_audio_network(bool online)
{
    if(!online && audio.voice!=QG_VOICE_IDLE) voice(QG_VOICE_ERROR,"请先连接无线网络");
}
bool qg_audio_command(qg_audio_cmd_t cmd,int value)
{
    switch(cmd){
    case QG_TALK:
        if(!net.connected) voice(QG_VOICE_ERROR,"请先连接无线网络");
        else {
            if(audio.voice==QG_VOICE_IDLE||audio.voice==QG_VOICE_ERROR){
                audio.turn=0;
                audio.text[0]=audio.question[0]=0;
            }
            voice_base=audio.turn;
            audio.playing=false;
            talk_start=lv_tick_get();
            voice(QG_VOICE_CONNECTING,"正在连接小智");
        }
        break;
    case QG_STOP:
        if(value || audio.voice==QG_VOICE_ACTIVATION){
            audio.turn=0;
            audio.text[0]=audio.question[0]=0;
        }
        voice(QG_VOICE_IDLE,"点按说话");break;
    case QG_PAUSE:voice(QG_VOICE_PAUSED,"点按继续，即可接着聊");break;
    case QG_MUSIC_SCAN:
        audio.tracks=mounted && demo?3:0;
        if(!audio.tracks){track(0);audio.playing=false;}
        else if(!audio.track) track(1);
        break;
    case QG_MUSIC_PLAY_PAUSE:
        if(audio.tracks){audio.playing=!audio.playing;music_tick=lv_tick_get();}
        break;
    case QG_MUSIC_PREV:case QG_MUSIC_NEXT:
        if(audio.tracks){
            unsigned delta=cmd==QG_MUSIC_NEXT?1:audio.tracks-1;
            track(1+(audio.track-1+delta)%audio.tracks);
            audio.playing=true;music_tick=lv_tick_get();
        }
        break;
    case QG_MUSIC_SEEK:audio.progress=value<0?0:value>1000?1000:(unsigned)value;break;
    case QG_MUSIC_STOP:audio.playing=false;audio.progress=0;break;
    case QG_VOLUME:audio.volume=value<0?0:value>100?100:value;break;
    case QG_CHIME:break;
    }
    SET(audio.music_status,!mounted?"未检测到 TF 卡":!audio.tracks?"未找到 MP3":audio.playing?"正在播放":"已暂停");
    return true;
}
void qg_audio_snapshot(qg_audio_state_t *out){if(out)*out=audio;}
bool qg_audio_sd_busy(void){return audio.playing;}


extern const uint8_t lake_land_start[],lake_port_start[];
static qg_media_mode_t mode;
static int selected,width,height,wall_id,photo_count;
static bool wide;
static uint16_t frame_pixels[480*320],wall_pixels[2][480*320],tiles[QG_THUMBS][QG_THUMB_SIZE*QG_THUMB_SIZE];
static lv_image_dsc_t frame,wall[2],thumb[QG_THUMBS];

/* Reuse the bundled lake at different zoom levels so tests need no camera or private photos. */
static void sample(lv_image_dsc_t *d,uint16_t *pixels,int w,int h,int id)
{
    if(w<=0 || h<=0 || w>480 || h>480 || w*h>480*320){*d=(lv_image_dsc_t){0};return;}
    int sw=w>=h?480:320,sh=w>=h?320:480;
    const uint16_t *src=(const uint16_t*)(w>=h?lake_land_start:lake_port_start);
    int crop_w=(sw*h<sh*w)?sw:sh*w/h,crop_h=crop_w*h/w;
    crop_w=crop_w*(90-id%5*9)/100;
    crop_h=crop_h*(90-id%5*9)/100;
    int left=(sw-crop_w)*(1+id%3)/4,top=(sh-crop_h)/2;
    for(int y=0;y<h;y++) for(int x=0;x<w;x++)
        pixels[y*w+x]=src[(top+y*crop_h/h)*sw+left+x*crop_w/w];
    *d=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=w,.h=h,.stride=w*2},.data=(const uint8_t*)pixels,.data_size=w*h*2};
}
void qg_media_init(void)
{
    photo_count=demo?8:0;
    media=(qg_media_state_t){.revision=1,.count=photo_count};
}
void qg_media_state(qg_media_state_t *out){if(out)*out=media;}
void qg_media_view(qg_media_mode_t view,bool landscape,int index,int w,int h)
{
    if(mode==view && wide==landscape && index==selected && width==w && height==h) return;
    mode=view;wide=landscape;selected=index;width=w;height=h;
    media.camera_ready=mode==MEDIA_CAMERA;
    media.message[0]=0;
    if(!mounted) SET(media.message,"未检测到 TF 卡");
    if(media.camera_ready || mode==MEDIA_PHOTO || mode==MEDIA_CROP)
        sample(&frame,frame_pixels,w,h,index<0?0:index+1);
    media.frame++;
    media.revision++;
}
bool qg_media_capture(void)
{
    if(!mounted || !media.camera_ready) return false;
    media.catalog_version++;media.count=++photo_count;
    SET(media.message,"已保存到相册");
    media.revision++;
    return true;
}
bool qg_media_delete(int index)
{
    if(index<0 || index>=media.count) return false;
    media.catalog_version++;media.count=--photo_count;
    SET(media.message,"已删除");
    media.revision++;
    return true;
}
bool qg_media_apply_wall(int index)
{
    if(index<0 || index>=media.count) return false;
    wall_id=index+1;
    sample(&wall[0],wall_pixels[0],320,480,wall_id);
    sample(&wall[1],wall_pixels[1],480,320,wall_id);
    media.has_wall=true;
    media.revision++;
    return true;
}
bool qg_media_reset_wall(void){media.has_wall=false;media.revision++;return true;}
void qg_media_rescan(void){media.count=mounted?photo_count:0;media.revision++;}
const lv_image_dsc_t *qg_media_frame(void)
{
    if(!media.camera_ready && ((mode!=MEDIA_PHOTO && mode!=MEDIA_CROP) || selected<0 || selected>=media.count)) return NULL;
    return frame.data?&frame:NULL;
}
const lv_image_dsc_t *qg_media_thumb(int slot)
{
    int i=mode==MEDIA_CAMERA?0:selected+slot;
    if(slot<0 || slot>=QG_THUMBS || i<0 || i>=media.count) return NULL;
    sample(&thumb[slot],tiles[slot],QG_THUMB_SIZE,QG_THUMB_SIZE,i+1);
    return &thumb[slot];
}
const lv_image_dsc_t *qg_media_wall(bool landscape){return media.has_wall?&wall[landscape]:NULL;}
bool qg_media_clear_cache(void){media.revision++;return true;}
bool qg_media_quiesce(uint32_t timeout_ms){(void)timeout_ms;return !media.busy;}

bool qg_storage(bool mount)
{
    if(!mount && (qg_audio_sd_busy()||!qg_media_quiesce(0))) return false;
    mounted=mount;
    qg_media_rescan();
    qg_audio_command(QG_MUSIC_SCAN,0);
    return true;
}
void qg_preview_init(system_info_t *info)
{
    const char *value=getenv("QG_DEMO");
    demo=value && !strcmp(value,"1");
    setup_test=getenv("QG_SETUP_TEST");
    info->flash_mb=32;
    info->ram_mb=8;
    SET(info->version,"0.7 · Preview");
    qg_net_init();
    qg_audio_init();
    qg_ble_init();
    qg_media_init();
}
void qg_preview_tick(system_info_t *info)
{
    if(info->sd_ok!=mounted){
        info->sd_ok=mounted;
        info->sd_free=mounted?UINT64_C(127832915968):0;
        info->sd_total=mounted?UINT64_C(127832948736):0;
        SET(info->sd_status,mounted?"TF 卡已挂载":"TF 卡已卸载");
    }
    if(net.portal) preview_setup();
    if(net.scanning && lv_tick_elaps(wifi_scan)>=850){
        net.scanning=false;
        net.scan_count=3;
        const char *names[]={"Studio Wi-Fi","Home 5G","Guest"};
        for(int i=0;i<net.scan_count;i++){SET(net.scan[i].ssid,names[i]);net.scan[i].rssi=-45-12*i;}
        net.revision++;
    }
    if(bt.scanning && lv_tick_elaps(bt_scan)>=1000){
        bt.scanning=false;
        if(!bt.count) bt.peers[0]=(qg_peer_t){"Desk Button","02:00:00:00:00:01",-56,false,false};
        if(bt.count<2) bt.peers[1]=(qg_peer_t){"BLE Remote","02:00:00:00:00:02",-71,false,false};
        bt.count=2;
        SET(bt.status,"扫描完成");
        bt.revision++;
    }
    if(audio.playing && lv_tick_elaps(music_tick)>=180){
        unsigned steps=lv_tick_elaps(music_tick)/180;
        music_tick+=steps*180;
        audio.progress+=steps;
        if(audio.progress>=1000) qg_audio_command(QG_MUSIC_NEXT,0);
    }
    if(audio.voice>=QG_VOICE_CONNECTING && audio.voice<=QG_VOICE_SPEAKING){
        static const char *const questions[]={"今天出门要带伞吗？","那几点去散步好？","散步半小时，来得及吗？","明天呢？"};
        static const char *const replies[]={"傍晚有阵雨，带把折叠伞吧。","下午三点吧。那时十五度，雨还没来。",
            "来得及。三点半回来，还能晒会儿太阳。","明天也有阵雨，最高十一度，记得添件外套。"};
        uint32_t elapsed=lv_tick_elaps(talk_start);
        if(elapsed<600)return;
        const char *test=voice_bound?NULL:getenv("QG_VOICE_DEMO");
        if(test && !strcmp(test,"activated") && elapsed>=3000){
            voice_bound=true;
            audio.text[0]=0;
            voice(QG_VOICE_IDLE,"已激活，开始对话");return;
        }
        if(test && (!strcmp(test,"activation")||!strcmp(test,"activated"))){
            SET(audio.text,"在手机打开 xiaozhi.me，登录后添加设备并输入激活码");
            voice(QG_VOICE_ACTIVATION,"激活码 000000");
            return;
        }
        if(test && !strcmp(test,"error")){
            voice(QG_VOICE_ERROR,"连接失败，请检查网络和时间");return;
        }
        unsigned cycle=(elapsed-600)/6800,phase=(elapsed-600)%6800;
        unsigned i=(voice_base+cycle)%4;
        if(phase>=2000){
            audio.turn=voice_base+cycle+1;
            SET(audio.question,questions[i]);
        }
        if(phase>=3200){
            voice(QG_VOICE_SPEAKING,"正在回答");
            SET(audio.text,replies[i]);
        }else if(phase>=2000){
            voice(QG_VOICE_THINKING,"正在思考");
            audio.text[0]=0;
        }else voice(QG_VOICE_LISTENING,"正在听");
    }
}


bool qg_media_delete_checked(int index,uint32_t version)
{
    return version==media.catalog_version && qg_media_delete(index);
}
uint32_t qg_media_submit_wall(int index,uint32_t version)
{
    if(index>=0 && version!=media.catalog_version) return 0;
    media.wall_success=index<0?qg_media_reset_wall():qg_media_apply_wall(index);
    media.wall_revision++;
    return ++media.wall_result;
}
