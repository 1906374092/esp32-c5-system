// Included by shell_ui.c. Services publish value snapshots. Only this task touches LVGL.
typedef enum {
    HUB, WIFI, PORTAL, RADIO, PEER, AUDIO, STORAGE, WALLS, CROP, ASSISTANT,
    AGENDA, PLAYER, WEATHER, CAMERA, GALLERY, PHOTO, WIFI_CLEAR, UNPAIR, REMOVE, REMOTE
} screen_t;
enum {
    XT_DISPLAY=100,XT_APPS,XT_DEVICE,XT_POWER,XT_SCAN,XT_RETRY,XT_FORGET,XT_PORTAL,
    XT_RADIO,XT_SEARCH,XT_PAIR,XT_DISCONNECT,XT_UNPAIR,XT_YES,XT_NO,
    XT_MOUNT,XT_CACHE,XT_CHIME,XT_MUTE,XT_TALK,XT_STOP,XT_PREV,XT_NEXT,XT_PLAY,
    XT_RESCAN,XT_REFRESH,XT_WEATHER,XT_GRID,XT_SHOT,XT_ALBUM,XT_CAMERA,XT_REMOVE,
    XT_USE,XT_APPLY,XT_ASPECT,XT_BACK,XT_FORWARD,XT_LIBRARY,XT_AI,XT_RESTORE,XT_SHOW_URL,XT_WIRE_AGAIN,
    XT_EVENT=200,XT_PEER=240,XT_PHOTO=280,XT_WALL=300
};
static screen_t view, phone_parent, crop_parent;
static EXT_RAM_BSS_ATTR qg_net_state_t net;
static EXT_RAM_BSS_ATTR qg_audio_state_t audio;
static qg_media_state_t media;
static EXT_RAM_BSS_ATTR qg_ble_state_t ble;
static int offset,photo_index,peer_index,style,choice;
static int64_t poll_at;
static int submitted_style,delete_index;
static uint32_t wall_job,delete_version,crop_version;
static int subtitle_y,subtitle_max;
static lv_obj_t *subtitle_label;
static bool show_scan,grid, phone_seen, phone_url, aspect, photo_open, choosing, applying, redraw;
static int64_t phone_deadline;
static uint8_t chime=1,last_loud=48;
static lv_obj_t *frame_obj,*song_pos,*vol_fill,*vol_text;
static int vol_x,vol_w,seek_x,seek_w;
static void go(page_t dest);
static void message(const char *text);
static void open_app(app_id_t id);
static const char *titles_x[]={"设置","Wi-Fi","手机设置","蓝牙","设备","声音","存储空间","桌面壁纸","预览",
    "小智","今日","音乐","天气","相机","相册","照片","忘记网络","移除绑定","删除照片","无线管理"};
static const char *wall_names[]={"晨屿","松岚","暮海","窗边咖啡"};
static void xbtn(int x,int y,int w,int h,const char *text,int code,bool primary)
{
    button(x,y,w,h,text,EXTRA_ACT,code,primary);
}
static lv_obj_t *line(int x,int y,int w,const lv_font_t *f,int color,const char *txt,bool centered)
{
    lv_obj_t *o=label(root,x,y,w,f,color,centered?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,txt);
    lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(o,f->line_height+2);return o;
}
static void footer(int n,const char **names,const int *codes,int primary)
{
    int w=(W-24-8*(n-1))/n;
    for(int i=0;i<n;i++) xbtn(12+i*(w+8),H-86,w,42,names[i],codes[i],i==primary);
}
#define PAIR(a,b,i,j) footer(2,(const char *[]){a,b},(int[]){i,j},1)
#define TRIO(a,b,c,i,j,k) footer(3,(const char *[]){a,b,c},(int[]){i,j,k},1)
static void info_box(const char *primary,const char *secondary)
{
    int y=land()?73:112, h=land()?129:178;
    box(root,16,y,W-32,h,22,PANEL,255);
    mid(root,27,y+h/2-36,W-54,F18,WHITE,primary);
    mid(root,27,y+h/2+4,W-54,F14,DIM,secondary);
}
static void confirm_box(const char *txt,const char *hint,int yes){
    info_box(txt,hint);
    PAIR("取消","确认",XT_BACK,yes);
}
static const lv_image_dsc_t *builtin(int number,bool horizontal)
{
    if(!number) return &walls[!horizontal];
    static lv_image_dsc_t scene;
    static uint16_t *pixels;
    static int last=-1;
    int k=(number-1)*2+!horizontal;
    if(last==k) return &scene;
    if(!pixels) pixels=malloc(320*480*2);
    if(!pixels) return &walls[!horizontal];
    int w=horizontal?480:320,h=horizontal?320:480;
    const uint8_t *src=scenes_start+k*320*480/2;
    for(int y=0;y<h;y+=2){
        uint16_t *row=pixels+y*w;
        for(int x=0;x<w;x+=2){row[x]=row[x+1]=src[0]|(src[1]<<8);src+=2;}
        memcpy(row+w,row,w*2);
    }
    scene=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=w,.h=h,.stride=w*2},.data_size=320*480*2,.data=(uint8_t*)pixels};
    last=k;return &scene;
}
static const lv_image_dsc_t *desktop_wall(void)
{
    const lv_image_dsc_t *p=media.has_wall?qg_media_wall(land()):NULL;
    return p?p:builtin(style,land());
}
static const char *card_status(app_id_t id)
{
    if(qg_installed.item[id].route==QG_NATIVE_ROUTE)return "继续使用";
    switch(id){
        case APP_MUSIC:return audio.playing?"正在播放":audio.track?"已暂停":"本地音乐";
        case APP_CAMERA:return "取景已停止";
        case APP_PHOTOS:return photo_open?"继续浏览":"最近照片";
        case APP_AI:return net.connected?"点按对话":"等待联网";
        case APP_WEATHER:return !net.weather.valid?"暂无预报":net.weather.condition;
        case APP_SCHEDULE:return net.event_count?"今日事项":"今日无安排";
        default:return id>=QG_FIRST_CARD?"卡片轻应用":shell_ready(id)?"继续使用":"尚未开放";
    }
}
static void hub(void)
{
    button(land()?123:92,6,80,35,"实体按键",OPEN_BUTTONS,0,false);
    static const struct {
        const char *name,*symbol;
        int code,color;
    } items[]={
        {"Wi-Fi",LV_SYMBOL_WIFI,WIFI,0x307BF8},
        {"蓝牙",LV_SYMBOL_BLUETOOTH,RADIO,0x536BE4},
        {"显示",LV_SYMBOL_TINT,XT_DISPLAY,0xEC882F},
        {"壁纸",LV_SYMBOL_IMAGE,WALLS,0x13A399},
        {"声音",LV_SYMBOL_VOLUME_MAX,AUDIO,0xE14C78},
        {"小智",LV_SYMBOL_AUDIO,XT_AI,0x6355E9},
        {"应用库",LV_SYMBOL_LIST,XT_APPS,0x7759D6},
        {"存储",LV_SYMBOL_DRIVE,STORAGE,0x2D85A0},
        {"关于",LV_SYMBOL_SETTINGS,XT_DEVICE,0x677B97}
    };
    char volume[12];
    snprintf(volume,sizeof volume,"%u%%",audio.volume);
    const char *values[]={net.connected?"已连接":net.configured?"未连接":"手机配网",
        ble.enabled?"已开启":"已关闭",land()?"横屏":"竖屏",media.has_wall?"相册":wall_names[style],
        audio.volume?volume:"已静音",shell_installed(s,APP_AI)?"官方服务":"去安装",
        "安装与卸载",sys.sd_ok?"TF 已挂载":"TF 卡","设备信息"};
    _Static_assert(sizeof(items)/sizeof(items[0])==sizeof(values)/sizeof(values[0]),"settings hints");
    if(!land())box(root,15,59,W-30,378,17,PANEL,255);
    for(int i=0;i<9;i++){
        if(land()){
            int x=14+i%3*153,y=54+i/3*75;
            lv_obj_t *cell=box(root,x,y,146,68,15,PANEL,255);
            badge(cell,11,19,items[i].color,items[i].symbol);
            left(cell,51,10,93,F18,WHITE,items[i].name);
            left(cell,51,38,93,F14,DIM,values[i]);
            hit(x,y,146,68,EXTRA_ACT,items[i].code);
        }else{
            int y=59+i*42;
            if(i)box(root,69,y,W-98,1,0,SOFT,255);
            badge(root,27,y+6,items[i].color,items[i].symbol);
            left(root,70,y+9,99,F18,WHITE,items[i].name);
            label(root,161,y+12,108,F14,DIM,LV_TEXT_ALIGN_RIGHT,values[i]);
            mid(root,276,y+11,19,LV_FONT_DEFAULT,DIM,LV_SYMBOL_RIGHT);
            hit(15,y,W-30,42,EXTRA_ACT,items[i].code);
        }
    }
}
static void toggle_at(int x,int y,bool enabled,int action)
{
    box(root,x,y,44,26,13,enabled?0x24B787:0x566680,255);
    box(root,x+(enabled?21:3),y+3,20,20,10,WHITE,255);
    hit(x-13,y-9,70,44,EXTRA_ACT,action);
}
static void radio_header(const char *status,bool wifi)
{
    box(root,15,50,W-30,44,14,PANEL,255);
    badge(root,25,57,wifi?0x307BF8:0x536BE4,wifi?LV_SYMBOL_WIFI:LV_SYMBOL_BLUETOOTH);
    line(65,63,W-152,F14,WHITE,status,false);
    toggle_at(W-72,59,wifi?net.enabled:ble.enabled,wifi?XT_POWER:XT_RADIO);
}
static void wifi_screen(void)
{
    char t[110];
    if(net.connected) snprintf(t,sizeof t,"%s   %d dBm",net.ssid,net.rssi);
    else snprintf(t,sizeof t,"%s",net.connecting?"连接中":net.error[0]?net.error:net.configured?"已保存":"请用手机配网");
    radio_header(t,true);
    int y=land()?101:119,rows=land()?3:6;
    if(show_scan){
        for(int i=0;i<rows && i+offset<net.scan_count;i++){
            int k=i+offset;
            line(23,y+i*39,W-116,F14,WHITE,net.scan[k].ssid,false);
            snprintf(t,sizeof t,"%d dBm",net.scan[k].rssi);left(root,W-89,y+i*39,80,F14,DIM,t);
        }
        if(net.scanning || !net.scan_count) mid(root,0,y,W,F14,DIM,net.scanning?"正在扫描":net.error[0]?net.error:"没有找到网络");
    }else if(net.connected){
        int h=land()?64:94;
        box(root,16,y,W-32,h,16,PANEL,255);
        left(root,33,y+h/2-22,154,F18,TEAL,"无线管理");
        left(root,33,y+h/2+4,152,F14,DIM,"应用与文件互传");
        line(W-165,y+h/2-10,142,F14,WHITE,net.ip,true);
        hit(16,y,W-32,h,EXTRA_ACT,REMOTE);
    }else if(!net.configured && !net.connected && !net.connecting){
        int h=H-105-y;
        box(root,16,y,W-32,h,16,PANEL,255);
        mid(root,20,y+h/2-32,W-40,F18,WHITE,"用手机扫码连接设备热点");
        mid(root,20,y+h/2+7,W-40,F14,DIM,"在手机网页选择 Wi-Fi 并输入密码");
    }else{
        box(root,16,y,W-32,land()?64:94,16,PANEL,255);
        snprintf(t,sizeof t,"%s%s",net.connected?net.ip:"离线",net.synced?"    已校时":"    使用板载时钟");
        mid(root,16,y+(land()?21:35),W-32,F14,DIM,t);
    }
    if(!show_scan){
        if(net.configured){
            xbtn(17,H-139,(W-42)/2,38,"重新连接",XT_RETRY,false);
            xbtn((W+8)/2,H-139,(W-42)/2,38,"忘记网络",WIFI_CLEAR,false);
        }
        PAIR("扫描网络",net.configured?"手机设置":"手机配网",XT_SCAN,XT_PORTAL);
    }else TRIO("上一页",net.scanning?"扫描中":"结束查看","下一页",XT_BACK,XT_SCAN,XT_FORWARD);
}
static void wire_screen(void)
{
    if(!net.wireless){
        info_box(phone_deadline?"正在开启管理":"管理已关闭",net.connected?"请在可信的 Wi-Fi 下使用":"请先连接 Wi-Fi 或开启热点");
        PAIR("热点配网",phone_deadline?"返回":"重新开启",XT_PORTAL,phone_deadline?XT_BACK:XT_WIRE_AGAIN);
        return;
    }
    if(!net.pair_code){
        info_box("浏览器已连接","离开此页将断开连接");
        PAIR("重新配对","结束管理",XT_WIRE_AGAIN,XT_BACK);
        return;
    }
    char url[44],pin[12],qr[64];
    snprintf(url,sizeof url,"http://%s/",net.ip);
    snprintf(pin,sizeof pin,"%06u",(unsigned)net.pair_code);
    snprintf(qr,sizeof qr,"%s#%s",url,pin);
    const int panel=202,x=land()?15:(W-panel)/2,y=land()?62:54;
    lv_obj_t *tile=box(root,x,y,panel,panel,12,0xffffff,255);
    lv_obj_t *code=lv_qrcode_create(tile);
    if(code)lv_qrcode_set_size(code,155);
    if(code && lv_qrcode_update(code,qr,strlen(qr))==LV_RESULT_OK)
        lv_obj_set_pos(code,(panel-155)/2,(panel-155)/2);
    else{
        if(code)lv_obj_delete(code);
        mid(tile,0,90,panel,F14,INK,"请手动输入网址");
    }
    int xx=land()?226:12,ww=W-xx-12,yy=land()?66:266;
    mid(root,xx,yy,ww,F18,WHITE,"同一 Wi-Fi 下扫码");
    mid(root,xx,yy+(land()?39:28),ww,F14,DIM,url);
    mid(root,xx,yy+(land()?76:53),ww,F24,TEAL,pin);
    mid(root,xx,yy+(land()?118:92),ww,F14,DIM,"电脑输入配对码 · 限时 10 分钟");
    int w=(ww-8)/2;
    xbtn(xx,H-86,w,42,"热点配网",XT_PORTAL,false);
    xbtn(xx+w+8,H-86,w,42,"结束管理",XT_BACK,true);
}
static void start_phone_setup(void)
{
    phone_seen=phone_url=false;
    phone_deadline=now_ms+10000;
    qg_portal(true);
}
static void phone_screen(void)
{
    if(phone_deadline){
        info_box("正在准备热点","热点最多开放 10 分钟");
        xbtn(W/2-78,H-86,156,42,"返回",XT_BACK,false);return;
    }
    if(net.phase==QG_SETUP_CONNECTED && net.connected){
        info_box("已连接 Wi-Fi",net.ssid);
        xbtn(W/2-78,H-86,156,42,"完成",XT_BACK,true);return;
    }
    if(net.phase==QG_SETUP_CONNECTING){
        info_box("正在连接 Wi-Fi","手机可能短暂断开，请在这里查看结果");
        xbtn(W/2-78,H-86,156,42,"返回",XT_BACK,false);return;
    }
    if(!net.portal){
        info_box(phone_seen?"热点已关闭":"未能开启热点",net.error[0]?net.error:"重新开启后，请扫描新的二维码");
        PAIR("返回","重新开启",XT_BACK,XT_PORTAL);return;
    }
    const char *url="http://192.168.4.1";
    char qr[80];
    if(phone_url) snprintf(qr,sizeof qr,"%s",url);
    else snprintf(qr,sizeof qr,"WIFI:T:WPA;S:%s;P:%s;;",net.ap_ssid,net.ap_key);
    // LVGL scales to whole pixels. Allow at least four white modules on each side.
    int panel=210,size=phone_url?25*6:33*5,margin=(panel-size)/2;
    int x=land()?14:(W-panel)/2,y=land()?59:53;
    lv_obj_t *tile=box(root,x,y,panel,panel,10,0xffffff,255);
    lv_obj_t *code=lv_qrcode_create(tile);
    if(code) lv_qrcode_set_size(code,size);
    if(code && lv_qrcode_update(code,qr,strlen(qr))==LV_RESULT_OK)
        lv_obj_set_pos(code,margin,margin);
    else{
        if(code) lv_obj_delete(code);
        mid(tile,0,77,panel,F18,INK,"二维码不可用");
        mid(tile,0,113,panel,F14,INK,phone_url?"请手动输入网址":"请手动连接热点");
    }
    hit(x,y,panel,panel,EXTRA_ACT,XT_SHOW_URL);
    int xx=land()?234:12,ww=W-xx-12,yy=land()?60:269;
    bool failed=net.phase==QG_SETUP_FAILED || net.phase==QG_SETUP_UNSAVED;
    const char *title=failed?"请在手机上重试":phone_url?"2  扫码打开设置":"1  扫码连接热点";
    const char *status=net.phone_joined?"手机已接入":"等待手机接入";
    if(land()){
        mid(root,xx,yy,ww,F14,net.phone_joined?TEAL:DIM,status);
        mid(root,xx,yy+25,ww,F18,failed?CORAL:WHITE,title);
        yy+=57;
    }else{
        snprintf(qr,sizeof qr,"%s  ·  %s",title,status);
        mid(root,xx,yy,ww,F18,failed?CORAL:WHITE,qr);
        yy+=27;
    }
    int step=land()?25:21;
    snprintf(qr,sizeof qr,"密码  %s",net.ap_key);
    mid(root,xx,yy,ww,F14,TEAL,net.ap_ssid);
    mid(root,xx,yy+step,ww,F14,WHITE,qr);
    const char *hint=net.phone_joined?"未弹出网页？请用浏览器打开":"提示无互联网时，请保持连接";
    line(xx,yy+2*step,ww,F14,failed?CORAL:DIM,failed?(net.error[0]?net.error:"Wi-Fi 连接失败"):hint,true);
    mid(root,xx,yy+3*step,ww,F18,TEAL,url);
    int w=(ww-8)/2;
    xbtn(xx,H-86,w,42,"结束设置",XT_BACK,false);
    xbtn(xx+w+8,H-86,w,42,phone_url?"显示热点码":"显示网址码",XT_SHOW_URL,true);
}
static bool linked(void){
    for(int i=0;i<ble.count;i++) if(ble.peers[i].linked) return true;
    return false;
}
static void radio_screen(void)
{
    int rows=land()?3:5,step=land()?44:54;
    char t[100];
    snprintf(t,sizeof t,"%s",ble.status[0]?ble.status:"低功耗蓝牙");
    radio_header(t,false);
    if(ble.enabled && ble.count){
        for(int i=0;i<rows && i+offset<ble.count;i++){
            int k=offset+i,y=98+i*step;
            qg_peer_t *p=&ble.peers[k];
            box(root,15,y,W-30,step-3,13,PANEL,255);
            line(28,y+step/2-10,W-136,F14,WHITE,p->name[0]?p->name:p->addr,false);
            snprintf(t,sizeof t,"%s",p->linked?"已连接 ›":p->bonded?"已绑定 ›":"附近 ›");
            mid(root,W-106,y+step/2-10,83,F14,p->bonded?TEAL:DIM,t);
            hit(15,y,W-30,step,EXTRA_ACT,XT_PEER+k);
        }
    }else mid(root,15,H/2-10,W-30,F14,DIM,ble.scanning?"正在查找附近设备":ble.enabled?"开启外设配对模式后扫描":"开启后可连接 BLE 外设");
    if(ble.enabled) TRIO("上一页",ble.scanning?"停止":linked()?"断开":"扫描","下一页",XT_BACK,linked()?XT_DISCONNECT:XT_SEARCH,XT_FORWARD);
}
static void peer_screen(void)
{
    if(peer_index>=ble.count){info_box("设备不在列表中","请返回重新扫描");return;}
    qg_peer_t *p=&ble.peers[peer_index];
    char t[112];
    int y=land()?62:100;
    box(root,16,y,W-32,land()?157:209,19,PANEL,255);
    line(26,y+13,W-52,F18,WHITE,p->name[0]?p->name:"BLE 外设",true);
    mid(root,18,y+45,W-36,F14,DIM,p->addr);
    snprintf(t,sizeof t,"%s    %d dBm    通知 %u",p->bonded?"已绑定":"未绑定",p->rssi,ble.notifications);
    mid(root,18,y+74,W-36,F14,DIM,t);
    mid(root,22,y+106,W-44,F14,TEAL,ble.status);
    if(ble.confirm && p->linked){PAIR("不匹配","确认配对",XT_NO,XT_YES);}
    else if(p->linked||ble.connecting) xbtn(W/2-75,H-85,150,42,ble.connecting?"取消连接":"断开连接",XT_DISCONNECT,false);
    else if(p->bonded){PAIR("忘记","重新连接",UNPAIR,XT_PAIR);}
    else {PAIR("取消","确认配对",XT_BACK,XT_PAIR);}
}
static void storage_screen(void)
{
    char t[80];
    int y=land()?55:80, h=land()?95:118;
    box(root,15,y,W-30,h,17,PANEL,255);
    badge(root,29,y+13,0x2D85A0,LV_SYMBOL_DRIVE);
    left(root,70,y+17,90,F18,WHITE,"TF 卡");
    const char *status=sys.sd_checked?(sys.sd_status[0]?sys.sd_status:sys.sd_ok?"已挂载":"未挂载"):"正在检测";
    line(136,y+19,W-161,F14,sys.sd_ok?TEAL:CORAL,status,true);
    if(sys.sd_ok && sys.sd_total){
        uint64_t a=sys.sd_total,b=sys.sd_free>a?a:sys.sd_free;
        snprintf(t,sizeof t,"可用 %.2f / %.2f GiB",(double)b/(1u<<30),(double)a/(1u<<30));
        left(root,31,y+h-47,W-62,F14,WHITE,t);
        int width=W-62,used=(int)(width*(a-b)/a);
        box(root,31,y+h-20,width,7,4,SOFT,255);
        if(a>b)box(root,31,y+h-20,used<3?3:used,7,4,TEAL,255);
    }else mid(root,23,y+h-40,W-46,F14,DIM,"检查 TF 卡和 FAT32 文件系统");
    int hint_y=y+h+10;
    box(root,15,hint_y,W-30,land()?60:91,16,PANEL,255);
    mid(root,27,hint_y+(land()?19:34),W-54,F14,DIM,media.message[0]?media.message:"清理缓存会保留照片和音乐");
    PAIR("清理缓存",sys.sd_ok?"安全卸载":"重新挂载",XT_CACHE,XT_MOUNT);
}
static void track_bar(int x,int y,int w,bool volume)
{
    box(root,x,y,w,9,5,SOFT,255);
    lv_obj_t *fill=box(root,x,y,5+(w-5)*(volume?audio.volume*10:audio.progress)/1000,9,5,TEAL,255);
    if(volume){vol_fill=fill;vol_x=x;vol_w=w;}
    else {song_pos=fill;seek_x=x;seek_w=w;}
    hit(x-6,y-16,w+12,42,volume?VOLUME:SEEK,0);
}
static void volume_row(int y)
{
    char t[16];snprintf(t,sizeof t,"%d%%",audio.volume);
    left(root,22,y-5,49,F14,DIM,"音量");
    track_bar(75,y,W-151,true);
    vol_text=mid(root,W-71,y-5,61,F14,TEAL,t);
}
static void sound_screen(void)
{
    int y=land()?57:104;
    box(root,15,y,W-30,94,17,PANEL,255);
    badge(root,29,y+12,0xE14C78,LV_SYMBOL_VOLUME_MAX);
    left(root,70,y+16,W-100,F18,WHITE,"媒体音量");
    volume_row(y+65);
    box(root,15,y+105,W-30,57,17,PANEL,255);
    badge(root,29,y+118,0xE68432,LV_SYMBOL_BELL);
    left(root,70,y+122,W-157,F18,WHITE,"专注提示音");
    toggle_at(W-72,y+120,chime,XT_CHIME);
    PAIR(audio.volume?"静音":"取消静音","试听",XT_MUTE,XT_RESTORE);
}
#include "voice_ui.inc"
static void schedule_screen(void)
{
    int rows=land()?3:5,step=land()?57:51;
    int x=15,y=55,w=W-30;
    if(sys.rtc_valid){
        char stamp[36];
        snprintf(stamp,sizeof stamp,"%d 年 %d 月",sys.local.tm_year+1900,sys.local.tm_mon+1);
        if(land()){
            lv_obj_t *day=box(root,x,y,136,164,17,PANEL,255);
            mid(day,0,18,136,F14,DIM,stamp);
            snprintf(stamp,sizeof stamp,"%02d",sys.local.tm_mday);
            mid(day,0,50,136,CLOCK,CORAL,stamp);
            static const char *days[]={"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};
            mid(day,0,121,136,F18,WHITE,days[clamp(sys.local.tm_wday,0,6)]);
            x=161;w=W-176;
        }else{
            lv_obj_t *day=box(root,x,y,w,69,17,PANEL,255);
            mid(day,0,22,w-98,F18,WHITE,stamp);
            snprintf(stamp,sizeof stamp,"%02d",sys.local.tm_mday);
            mid(day,w-98,6,98,CLOCK,CORAL,stamp);
            y=134;
        }
    }
    if(!net.event_count){
        int h=land()?164:250;
        lv_obj_t *empty=box(root,x,y,w,h,17,PANEL,255);
        mid(empty,0,h/2-32,w,F18,WHITE,"今天没有安排");
        mid(empty,0,h/2+4,w,F14,DIM,"通过手机添加日程，可离线查看");
    }
    for(int i=0;i<rows&&i+offset<net.event_count;i++){
        qg_event_t *e=&net.events[i+offset];
        int top=y+i*step,cy=top+(step-6)/2;
        box(root,x,top,w,step-6,14,PANEL,255);
        left(root,x+12,cy-11,60,F18,e->done?DIM:TEAL,e->time);
        line(x+78,cy-10,w-124,F14,e->done?DIM:WHITE,e->title,false);
        box(root,x+w-35,cy-11,22,22,11,e->done?0x22B380:SOFT,255);
        if(e->done)mid(root,x+w-35,cy-8,22,LV_FONT_DEFAULT,WHITE,LV_SYMBOL_OK);
        hit(x,top,w,step-6,EXTRA_ACT,XT_EVENT+offset+i);
    }
    if(net.event_count>rows) TRIO("上一页","手机编辑","下一页",XT_BACK,XT_PORTAL,XT_FORWARD);
    else xbtn(W/2-83,H-86,166,42,"手机编辑",XT_PORTAL,true);
}
// Previews point into flash. builtin() owns one reusable full-screen buffer and
// must not be called for several different scenes in the same LVGL frame.
static const lv_image_dsc_t *wall_sample(int index)
{
    if(!index)return &walls[0];
    static lv_image_dsc_t samples[3];
    lv_image_dsc_t *p=&samples[index-1];
    if(!p->data){
        *p=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
            .w=240,.h=160,.stride=480},.data_size=240*160*2,
            .data=scenes_start+(index-1)*240*160*4};
    }
    return p;
}
static lv_obj_t *picture_tile(int x,int y,int w,int h,const lv_image_dsc_t *src)
{
    lv_obj_t *tile=box(root,x,y,w,h,13,PANEL,255);
    if(src){
        lv_obj_set_style_clip_corner(tile,true,0);
        lv_obj_t *picture=image(tile,0,0,src);
        lv_obj_set_size(picture,w,h);
        lv_image_set_inner_align(picture,LV_IMAGE_ALIGN_COVER);
    }
    return tile;
}
static void music_key(int cx,int cy,int code,const char *glyph)
{
    bool main_key=code==XT_PLAY;
    if(main_key)box(root,cx-25,cy-25,50,50,25,WHITE,255);
    mid(root,cx-24,cy-(LV_FONT_DEFAULT)->line_height/2,48,LV_FONT_DEFAULT,main_key?INK:WHITE,glyph);
    hit(cx-27,cy-25,54,50,EXTRA_ACT,code);
}
static void player_screen(void)
{
    char t[125];
    if(!audio.tracks){
        info_box(audio.music_status[0]?audio.music_status:"暂无音乐",sys.sd_ok?"请把 MP3 放在 TF 卡的 music 目录":"请插入 TF 卡后重新扫描");
        PAIR("存储","重新扫描",STORAGE,XT_RESCAN);return;
    }
    int art=land()?182:154, ax=land()?20:(W-art)/2,ay=land()?70:53;
    picture_tile(ax,ay,art,art,wall_sample(audio.track?(audio.track-1)%3:0));
    box(root,ax+art-39,ay+8,31,31,15,BG,218);
    mid(root,ax+art-39,ay+15,31,LV_FONT_DEFAULT,WHITE,LV_SYMBOL_REFRESH);
    hit(ax,ay,art,art,EXTRA_ACT,XT_RESCAN);
    int x=land()?223:24,w=W-x-(land()?20:24),y=land()?65:219;
    line(x,y,w,F18,WHITE,audio.title,true);
    snprintf(t,sizeof t,"%u / %u   %s",audio.track,audio.tracks,audio.music_status);
    line(x,y+31,w,F14,DIM,t,true);
    track_bar(x+7,y+76,w-14,false);
    int vy=y+121;
    mid(root,x,vy-4,25,LV_FONT_DEFAULT,DIM,audio.volume?LV_SYMBOL_VOLUME_MID:LV_SYMBOL_MUTE);
    track_bar(x+31,vy,w-84,true);
    snprintf(t,sizeof t,"%u%%",audio.volume);
    vol_text=mid(root,x+w-49,vy-5,49,F14,TEAL,t);
    int cy=land()?239:398,cx=x+w/2;
    music_key(cx-72,cy,XT_PREV,LV_SYMBOL_PREV);
    music_key(cx,cy,XT_PLAY,audio.playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY);
    music_key(cx+72,cy,XT_NEXT,LV_SYMBOL_NEXT);
}
#include "weather_ui.inc"
static void live_view(int x,int y,int w,int h,qg_media_mode_t mode)
{
    box(root,x,y,w,h,14,0x060F1B,255);
    qg_media_view(mode,mode==MEDIA_CROP?aspect:land(),mode==MEDIA_CAMERA?0:photo_index,w,h);
    const lv_image_dsc_t *pic=qg_media_frame();
    if(pic) frame_obj=image(root,x,y,pic);
    else mid(root,x+6,y+h/2-11,w-12,F14,DIM,media.message[0]?media.message:"载入中");
    if(mode==MEDIA_CAMERA&&grid){
        for(int i=1;i<3;i++){
            box(root,x+w*i/3,y,1,h,0,WHITE,90);
            box(root,x,y+h*i/3,w,1,0,WHITE,90);
        }
    }
}
static void camera_screen(void)
{
    int w=land()?334:288,h=land()?222:278;
    live_view(16,55,w,h,MEDIA_CAMERA);
    const lv_image_dsc_t *thumb=qg_media_thumb(0);
    int cx=land()?416:160,cy=land()?174:389;
    int x=land()?cx-30:35,y=land()?61:cy-30;
    lv_obj_t *tile=picture_tile(x,y,60,60,thumb);
    if(!thumb)mid(tile,0,21,60,F14,DIM,"相册");
    hit(x-2,y-2,64,64,EXTRA_ACT,XT_ALBUM);
    box(root,cx-33,cy-33,66,66,33,WHITE,255);
    box(root,cx-30,cy-30,60,60,30,BG,255);
    box(root,cx-26,cy-26,52,52,26,media.busy?CORAL:WHITE,255);
    hit(cx-38,cy-38,76,76,EXTRA_ACT,XT_SHOT);
    x=land()?cx-24:231;y=land()?225:cy-24;
    lv_obj_t *control=box(root,x,y,48,48,24,grid?0x326DE8:SOFT,255);
    for(int i=0;i<2;i++){
        box(control,19+8*i,13,2,22,1,WHITE,255);
        box(control,13,19+8*i,22,2,1,WHITE,255);
    }
    hit(x-4,y-4,56,56,EXTRA_ACT,XT_GRID);
    if(media.message[0]){
        box(root,24,55+h-37,w-16,31,15,BG,215);
        line(31,55+h-30,w-30,F14,WHITE,media.message,true);
    }
}
static void gallery_screen(void)
{
    int start=(photo_index/6)*6;
    qg_media_view(MEDIA_GRID,land(),start,0,0);
    if(!media.count){
        info_box(media.busy?"正在读取":"相册为空",media.message[0]?media.message:"用相机拍下第一张照片");
        PAIR("存储","打开相机",STORAGE,XT_CAMERA);return;
    }
    int columns=land()?3:2,width=land()?145:141,height=land()?82:106;
    for(int i=0;i<QG_THUMBS && i+start<media.count;i++){
        int x=15+i%columns*(width+7),y=55+i/columns*(height+7);
        const lv_image_dsc_t *p=qg_media_thumb(i);
        lv_obj_t *tile=picture_tile(x,y,width,height,p);
        if(!p)mid(tile,0,(height-19)/2,width,F14,DIM,"···");
        hit(x,y,width,height,EXTRA_ACT,XT_PHOTO+i);
    }
    if(media.count>QG_THUMBS){
        char t[44];snprintf(t,sizeof t,"%d / %d",start/6+1,(media.count+5)/6);
        box(root,21,60,70,24,12,BG,218);
        mid(root,21,63,70,F14,WHITE,t);
        TRIO("上一页","相机","下一页",XT_BACK,XT_CAMERA,XT_FORWARD);
    }else xbtn((W-142)/2,H-86,142,42,"打开相机",XT_CAMERA,true);
}
static void photo_screen(void)
{
    char t[36];snprintf(t,sizeof t,"%d / %d",photo_index+1,media.count);
    live_view(14,53,W-28,H-147,MEDIA_PHOTO);
    box(root,23,61,79,25,12,BG,218);
    mid(root,23,64,79,F14,WHITE,t);
    for(int i=0;i<2;i++){
        if(i?photo_index+1>=media.count:!photo_index)continue;
        int x=i?W-58:22,y=53+(H-147)/2-18;
        box(root,x,y,36,36,18,BG,180);
        mid(root,x,y+9,36,LV_FONT_DEFAULT,WHITE,i?LV_SYMBOL_RIGHT:LV_SYMBOL_LEFT);
        hit(x-4,y-4,44,44,EXTRA_ACT,i?XT_FORWARD:XT_BACK);
    }
    if(media.message[0]) {
        box(root,28,H-129,W-56,30,15,BG,205);
        line(32,H-124,W-64,F14,WHITE,media.message,true);
    }
    TRIO("相机","设为壁纸","删除",XT_CAMERA,XT_USE,REMOVE);
}
static void wall_screen(void)
{
    int w=(W-42)/2,h=land()?81:161;
    for(int i=0;i<4;i++){
        int x=16+i%2*(w+10),y=55+i/2*(h+8);
        lv_obj_t *tile=picture_tile(x,y,w,h,wall_sample(i));
        box(tile,0,h-27,w,27,0,0x101E3E,225);
        mid(tile,0,h-23,w,F14,WHITE,wall_names[i]);
        if(!media.has_wall && style==i){
            box(tile,w-33,7,25,25,13,0x306DE9,255);
            mid(tile,w-33,11,25,LV_FONT_DEFAULT,WHITE,LV_SYMBOL_OK);
        }
        hit(x,y,w,h,EXTRA_ACT,XT_WALL+i);
    }
    PAIR("恢复默认","从相册选",XT_WALL,XT_LIBRARY);
}
static void crop_screen(void)
{
    int h=H-151;
    if(choice<0) live_view(16,55,W-32,h,MEDIA_CROP);
    else{
        const lv_image_dsc_t *pic=builtin(choice,aspect);
        int w=aspect?480:320,ph=aspect?320:480,k=(W-36)*256/w;
        if(k>h*256/ph) k=h*256/ph;
        lv_obj_t *o=image(root,(W-w*k/256)/2,55+(h-ph*k/256)/2,pic);
        lv_image_set_pivot(o,0,0);lv_image_set_scale(o,k);
    }
    TRIO("取消",aspect?"看竖屏":"看横屏",applying?"保存中":"应用",XT_BACK,XT_ASPECT,XT_APPLY);
}
static void render_extra(void)
{
    switch(view){
    case HUB:hub();break;
    case WIFI:wifi_screen();break;
    case REMOTE:wire_screen();break;
    case PORTAL:phone_screen();break;
    case RADIO:radio_screen();break;
    case PEER:peer_screen();break;
    case AUDIO:sound_screen();break;
    case STORAGE:storage_screen();break;
    case WALLS:wall_screen();break;
    case CROP:crop_screen();break;
    case ASSISTANT:assistant_screen();break;
    case AGENDA:schedule_screen();break;
    case PLAYER:player_screen();break;
    case WEATHER:weather_screen();break;
    case CAMERA:camera_screen();break;
    case GALLERY:gallery_screen();break;
    case PHOTO:photo_screen();break;
    case WIFI_CLEAR:confirm_box("忘记当前网络？","下次连接需要重新配网",XT_FORGET);break;
    case UNPAIR:confirm_box("移除绑定？","下次连接需要重新配对",XT_UNPAIR);break;
    case REMOVE:confirm_box("删除这张照片？","删除后无法恢复，已用壁纸会保留",XT_REMOVE);break;
    }
}
static void leave_extra(void)
{
    if(page!=EXTRA) return;
    if(view==ASSISTANT) voice_leave(false);
    if(view==WEATHER) weather_release();
    if(view==RADIO) qg_ble_request(BT_CANCEL,0);
    if(view==PEER && ble.confirm) qg_ble_request(BT_REJECT,0);
    if(view==REMOTE){
        qg_wireless(false);phone_deadline=0;
        net.wireless=false;net.pair_code=0;
    }
    if(view==PORTAL){
        if(net.portal || phone_deadline) qg_portal(false);
        phone_deadline=0;
        memset(net.ap_key,0,sizeof net.ap_key);
        memset(net.ap_ssid,0,sizeof net.ap_ssid);
    }
    if(view==PHOTO || view==GALLERY || view==CAMERA || view==CROP || view==REMOVE)
        qg_media_view(MEDIA_OFF,land(),0,0,0);
}
static screen_t wifi_parent=HUB,storage_parent=HUB;
static void enter(screen_t dst)
{
    if(page==EXTRA && dst==WIFI && view!=WIFI_CLEAR && view!=PORTAL && view!=REMOTE) wifi_parent=view;
    if(page==EXTRA && dst==STORAGE) storage_parent=view;
    if(dst==PORTAL) phone_parent=view==REMOTE?WIFI:view;
    if(dst==WIFI) show_scan=false;
    if(dst==CROP){aspect=land();crop_parent=view;crop_version=media.catalog_version;}
    if(dst==STORAGE&&sys.sd_ok) qg_storage(true);
    if(dst==ASSISTANT) subtitle_y=0;
    if(dst==WEATHER) weather_reset();
    if(dst==PHOTO || dst==GALLERY) photo_open=dst==PHOTO;
    if(dst==RADIO && view!=PEER) peer_index=0;
    if(dst==PLAYER && !audio.playing) qg_audio_command(QG_MUSIC_SCAN,0);
    // Keep the selected photo alive while asking for deletion confirmation.
    if(!(page==EXTRA && view==PHOTO && dst==REMOVE)) leave_extra();
    if(dst==PORTAL)start_phone_setup();
    if(dst==REMOTE && net.connected){phone_deadline=now_ms+8000;qg_wireless(true);}
    view=dst;offset=0;page=EXTRA;notice=NULL;draw();
}
static void back_extra(void)
{
    if(view==ASSISTANT && voice_back())return;
    switch(view){
        case WIFI:enter(wifi_parent);break;
        case REMOTE:case WIFI_CLEAR:enter(WIFI);break;
        case STORAGE:enter(storage_parent);break;
        case PORTAL:enter(phone_parent);break;
        case RADIO:case AUDIO:case WALLS:enter(HUB);break;
        case PEER:enter(RADIO);break;
        case UNPAIR:enter(PEER);break;
        case CROP:enter(crop_parent);break;
        case REMOVE:enter(PHOTO);break;
        case PHOTO:enter(GALLERY);break;
        case GALLERY:if(choosing){choosing=false;enter(WALLS);}else go(origin);break;
        default:go(origin);break;
    }
}
static void extra_app(app_id_t id)
{
    choosing=false;
    switch(id){
        case APP_SETTINGS:enter(HUB);break;
        case APP_AI:enter(ASSISTANT);break;
        case APP_SCHEDULE:enter(AGENDA);break;
        case APP_MUSIC:enter(PLAYER);break;
        case APP_WEATHER:enter(WEATHER);break;
        case APP_CAMERA:enter(CAMERA);break;
        case APP_PHOTOS:enter(photo_open&&media.count?PHOTO:GALLERY);break;
        default:go(FOCUS);break;
    }
}
static void end_task(app_id_t id)
{
    native_forget(id);
    if(id==APP_MUSIC) qg_audio_command(QG_MUSIC_STOP,0);
    if(id==APP_AI) voice_leave(true);
    if(id==APP_PHOTOS){photo_open=false;photo_index=0;}
}
static void paginate(int dir)
{
    int n=0,step=1;
    switch(view){
        case PHOTO:photo_index=clamp(photo_index+dir,0,media.count?media.count-1:0);break;
        case GALLERY:photo_index=clamp(photo_index/6+dir,0,media.count?(media.count-1)/6:0)*6;break;
        case AGENDA:n=net.event_count;step=land()?3:5;break;
        case RADIO:n=ble.count;step=land()?3:5;break;
        case WIFI:n=net.scan_count;step=land()?3:6;break;
        default:break;
    }
    if(n) offset=clamp(offset/step+dir,0,(n-1)/step)*step;
    draw();
}
static void audio_cmd(qg_audio_cmd_t command,int arg)
{
    if(!qg_audio_command(command,arg)) message("音频忙，请重试");
}
static void extra_action(int code)
{
    if(view==WEATHER && weather_action(code))return;
    if(view==ASSISTANT && voice_action(code))return;
    if(code>=XT_WALL){choice=code-XT_WALL;enter(CROP);return;}
    if(code>=XT_PHOTO){photo_index=photo_index/6*6+code-XT_PHOTO;enter(PHOTO);return;}
    if(code>=XT_PEER){peer_index=code-XT_PEER;enter(PEER);return;}
    if(code>=XT_EVENT){if(code-XT_EVENT<net.event_count) qg_event_toggle(net.events[code-XT_EVENT].id);return;}
    if(code==REMOVE){
        if(!frame_obj||media.busy){message("请等待照片载入");return;}
        delete_version=media.catalog_version;delete_index=photo_index;
    }
    if(code<XT_DISPLAY){enter((screen_t)code);return;}
    switch(code){
        case XT_WIRE_AGAIN:enter(REMOTE);break;
        case XT_DISPLAY:go(SETTINGS);break;
        case XT_APPS:market_open();break;
        case XT_DEVICE:go(DEVICE);break;
        case XT_AI:open_app(APP_AI);break;
        case XT_POWER:show_scan=false;qg_wifi_enable(!net.enabled);break;
        case XT_SCAN:
            if(!net.enabled){message("请先开启 Wi-Fi");break;}
            show_scan=!show_scan;
            if(show_scan) {offset=0;qg_wifi_scan();}
            draw();break;
        case XT_RETRY:qg_wifi_reconnect();break;
        case XT_FORGET:qg_wifi_forget();enter(WIFI);break;
        case XT_PORTAL:
            if(view==PORTAL){start_phone_setup();draw();}
            else enter(PORTAL);
            break;
        case XT_SHOW_URL:phone_url=!phone_url;draw();break;
        case XT_RADIO:qg_ble_request(ble.enabled?BT_OFF:BT_ON,0);offset=0;break;
        case XT_SEARCH:qg_ble_request(ble.scanning?BT_CANCEL:BT_SEARCH,0);offset=0;break;
        case XT_PAIR:if(linked())message("请先断开当前设备");else qg_ble_request(BT_LINK,peer_index);break;
        case XT_DISCONNECT:qg_ble_request(BT_DROP,peer_index);break;
        case XT_YES:case XT_NO:qg_ble_request(code==XT_YES?BT_ACCEPT:BT_REJECT,peer_index);break;
        case XT_UNPAIR:
            if(linked()) message("请先断开当前设备");
            else {qg_ble_request(BT_FORGET,peer_index);enter(RADIO);}
            break;
        case XT_MOUNT:if(!qg_storage(!sys.sd_ok)) message("存储操作进行中");break;
        case XT_CACHE:if(!qg_media_clear_cache()) message("请检查 TF 卡或稍后重试");break;
        case XT_CHIME:
            if(qg_option_set("chime",!chime)){chime=!chime;draw();if(chime) audio_cmd(QG_CHIME,0);}
            else message("保存失败");
            break;
        case XT_MUTE:
            if(audio.volume) last_loud=audio.volume;
            audio_cmd(QG_VOLUME,audio.volume?0:last_loud);break;
        case XT_RESTORE:audio_cmd(QG_CHIME,0);break;
        case XT_TALK:audio_cmd(QG_TALK,0);break;
        case XT_STOP:audio_cmd(QG_STOP,0);break;
        case XT_PREV:audio_cmd(QG_MUSIC_PREV,0);break;
        case XT_NEXT:audio_cmd(QG_MUSIC_NEXT,0);break;
        case XT_PLAY:audio_cmd(QG_MUSIC_PLAY_PAUSE,0);break;
        case XT_RESCAN:audio_cmd(QG_MUSIC_SCAN,0);break;
        case XT_REFRESH:qg_weather_refresh();break;
        case XT_GRID:grid=!grid;draw();break;
        case XT_SHOT:if(!qg_media_capture()) message(media.camera_ready?"请检查卡或等待保存":"取景尚未就绪");break;
        case XT_ALBUM:photo_index=0;photo_open=media.count>0;open_app(APP_PHOTOS);break;
        case XT_CAMERA:open_app(APP_CAMERA);break;
        case XT_REMOVE:
            if(qg_media_delete_checked(delete_index,delete_version)) enter(GALLERY);else {enter(GALLERY);message("照片已变化，请重新选择");}
            break;
        case XT_USE:if(frame_obj){choice=-1;enter(CROP);}else message("请等待照片载入");break;
        case XT_ASPECT:aspect=!aspect;draw();break;
        case XT_APPLY:
            if(applying) break;
            if(choice>=0 && !media.has_wall){
                if(qg_option_set("wall",choice)){style=choice;go(HOME);}
                else message("保存失败");
            }else if(choice<0 && !frame_obj) message("请等待预览载入");
            else {
                submitted_style=choice;
                wall_job=qg_media_submit_wall(choice<0?photo_index:-1,crop_version);
                if(wall_job){applying=true;draw();}
                else message("照片已变化或存储忙");
            }
            break;
        case XT_LIBRARY:if(!shell_installed(s,APP_PHOTOS)){open_app(APP_PHOTOS);break;}choosing=true;photo_index=0;enter(GALLERY);break;
        case XT_BACK:
            if((view==GALLERY&&media.count)||view==PHOTO||view==AGENDA||view==RADIO||(view==WIFI&&show_scan)) paginate(-1);
            else back_extra();
            break;
        case XT_FORWARD:paginate(1);break;
        default:break;
    }
}
static void media_slider(action_t op,int x,bool commit)
{
    bool vol=op==VOLUME;
    int width=vol?vol_w:seek_w,base=vol?vol_x:seek_x;
    if(!width) return;
    int value=clamp(x-base,0,width)*1000/width;
    lv_obj_t *bar=vol?vol_fill:song_pos;
    if(bar) lv_obj_set_width(bar,5+(width-5)*value/1000);
    if(vol&&vol_text){
        char t[15];snprintf(t,sizeof t,"%d%%",value/10);lv_label_set_text(vol_text,t);
    }
    if(commit) audio_cmd(vol?QG_VOLUME:QG_MUSIC_SEEK,vol?value/10:value);
}
static bool extra_swipe(int dir)
{
    if(page!=EXTRA) return false;
    if(view!=PHOTO&&view!=GALLERY&&view!=AGENDA&&view!=RADIO&&!(view==WIFI&&show_scan)) return false;
    paginate(dir);return true;
}
static void services_init(void)
{
    uint8_t n=0;
    if(qg_option_get("wall",&n)&&n<4) style=n;
    qg_option_get("chime",&chime);
    qg_net_snapshot(&net);qg_audio_network(net.connected);
    qg_audio_snapshot(&audio);qg_media_state(&media);qg_ble_snapshot(&ble);
}
static bool awake_required(void)
{
    return page==EXTRA && (view==CAMERA || (view==PORTAL&&net.portal) || (view==REMOTE&&(net.wireless||phone_deadline)) ||
        (view==ASSISTANT && audio.voice>=QG_VOICE_CONNECTING && audio.voice<=QG_VOICE_SPEAKING));
}
static void poll_services(void)
{
    if(now_ms<poll_at || pressed) return;
    poll_at=now_ms+((page==EXTRA && view==CAMERA)?46:145);
    bool online=net.connected,joined=net.phone_joined;
    if(phone_deadline && now_ms>=phone_deadline){phone_deadline=0;redraw=true;}
    if(qg_net_snapshot(&net)){
#ifdef ESP_PLATFORM
        static int last_net_flags=-1;
        int flags=net.connected|(net.portal<<1)|(net.synced<<2)|(net.weather.valid<<3)|(net.weather.cached<<4)|(net.error[0]?32:0);
        if(flags!=last_net_flags) {
            ESP_LOGI("qg_state","wifi=%d ap=%d synced=%d forecast=%d cached=%d error=%d",
                net.connected,net.portal,net.synced,net.weather.valid,net.weather.cached,net.error[0]!=0);
            last_net_flags=flags;
        }
#endif
        if(page==EXTRA && view==REMOTE && net.wireless)phone_deadline=0;
        if(online!=net.connected) qg_audio_network(net.connected);
        if(page==EXTRA && view==PORTAL){
            if(net.portal || net.phase==QG_SETUP_FAILED) phone_deadline=0;
            if(net.portal){
                if(!phone_seen || joined!=net.phone_joined) phone_url=net.phone_joined;
                phone_seen=true;
            }
        }
        if(page==HOME || page==DEVICE || (page==EXTRA &&
            (view==HUB||view==AGENDA||view==ASSISTANT||view==WEATHER||view==PORTAL||view==REMOTE||view==WIFI))) redraw=true;
    }
#ifdef ESP_PLATFORM
    if(page==EXTRA && view==REMOTE && qg_wire_setup_requested()){enter(PORTAL);return;}
#endif
    if(qg_ble_snapshot(&ble) && page==EXTRA && (view==RADIO||view==PEER||view==HUB)) redraw=true;
    static EXT_RAM_BSS_ATTR qg_audio_state_t next;
    qg_audio_snapshot(&next);
#ifdef ESP_PLATFORM
    if(audio.voice!=next.voice) ESP_LOGI("qg_state","voice=%d",next.voice);
#endif
    if(strcmp(audio.text,next.text))subtitle_y=0;
    if(page==EXTRA && (view==PLAYER||view==AUDIO||view==ASSISTANT||view==HUB)){
        if(song_pos && next.progress!=audio.progress) lv_obj_set_width(song_pos,5+(seek_w-5)*next.progress/1000);
        audio.progress=next.progress;
        if(memcmp(&audio,&next,sizeof next)) redraw=true;
    }
    audio=next;
    if(page==EXTRA && view==ASSISTANT)voice_tick();
    qg_media_state_t old=media;
    qg_media_state(&media);
    if(media.revision!=old.revision){
        photo_index=clamp(photo_index,0,media.count?media.count-1:0);
        if(page==EXTRA && (view==CAMERA||view==GALLERY||view==PHOTO||view==CROP||view==STORAGE||view==WALLS)) redraw=true;
        if(page==HOME && media.wall_revision!=old.wall_revision) redraw=true;
        if(page==EXTRA && view==CROP && choice<0 && !applying && crop_version!=media.catalog_version){
            enter(GALLERY);message("照片已变化，请重新选择");return;
        }
        if(page==EXTRA && view==REMOVE && delete_version!=media.catalog_version){
            enter(GALLERY);message("照片已变化，请重新选择");return;
        }
        if(applying && media.wall_result==wall_job){
            applying=false;
            bool success=media.wall_success;
            if(success && submitted_style>=0){
                success=qg_option_set("wall",submitted_style);
                if(success) style=submitted_style;
            }
            if(page==EXTRA && view==CROP && choice==submitted_style){
                if(success) go(HOME);else message("壁纸保存失败");
                return;
            }
        }
    }
    if(page==EXTRA && (view==PHOTO||view==CAMERA||view==CROP) && old.frame!=media.frame && !redraw){
        if(frame_obj){
            const lv_image_dsc_t *src=qg_media_frame();
            if(src){lv_image_set_src(frame_obj,src);lv_obj_invalidate(frame_obj);}
            else redraw=true;
        }else redraw=true;
    }
    if(redraw && !sleeping){redraw=false;draw();}
}
