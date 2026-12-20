// Mac controls and the corresponding glance views share one authenticated snapshot.
static void sd_track(void){
    int w=land()?218:274,x=land()?239:23,y=land()?85:251;
    box(root,0,0,W,H,0,0x4D2E3B,255);
    sd_caption("Mac 音乐",SD_MUSIC);
    sd_album(root,land()?23:72,land()?66:55,176);
    bool online=companion.link&&!sd_locked();
    const char *title=!online?(sd_locked()?"Mac 已锁定":"Mac 离线"):!companion.title[0]?"暂无曲目":companion.title;
    sd_text(root,x,y,w,F24,WHITE,title);
    sd_text(root,x,y+34,w,F14,0xF2C9CC,online?companion.artist:"");
    sd_rail_x=x;sd_rail_w=w;
    box(root,x,y+70,w,5,3,0x886174,255);
    sd_progress=box(root,x,y+70,1,5,3,0xFFE0BF,255);
    sd_position=left(root,x,y+80,w,F14,0xFADBCC,"");
    if(online&&companion.dur)sd_tap(x,y+52,w,43,SD_SEEK_SET);
    int cy=y+107;
    sd_hot(x+1,cy,SD_PREV,WHITE,QG_CMD_PREV);
    box(root,x+w/2-24,cy-3,48,48,24,0xFFE3C8,255);
    sd_hot(x+w/2-21,cy,companion.flags&QG_PLAYING?SD_PAUSE:SD_PLAY,INK,QG_CMD_PLAY);
    sd_hot(x+w-43,cy,SD_NEXT,WHITE,QG_CMD_NEXT);
}
static void sd_progress_update(void){
    if(!sd_progress||!sd_position)return;
    uint32_t end=companion.dur;
    uint32_t pos=sd_slider_value>=0?(uint32_t)sd_slider_value:companion.pos;
    if(pos>end)pos=end;
    lv_obj_set_width(sd_progress,end?(int)((uint64_t)sd_rail_w*pos/end):0);
    char detail[48];
    if(end)snprintf(detail,sizeof detail,"%u:%02u   /   %u:%02u",(unsigned)pos/60,(unsigned)pos%60,(unsigned)end/60,(unsigned)end%60);
    else strcpy(detail,"--:--");
    lv_label_set_text(sd_position,detail);
}
static void sd_stats(bool codex){
    sd_caption(codex?"Codex":"伴侣服务",codex?SD_CODE:SD_SERVER);
    lv_obj_t *p=box(root,14,52,W-28,H-106,20,codex?0x16403F:0x19344F,255);
    char main[32]="--",sub[80]="",top[60]="";
    const int middle=(H-106)/2;
    if(codex){
#ifdef QG_HOST_PULSE
        qg_task_t *t=&pulse.data.task[0];
        if(pulse.link && !(pulse.data.flags&2) && t->id && !sd_locked()){
            snprintf(top,sizeof top,"%s",sd_codex_busy()?"正在生成":t->state==5?"任务已完成":"任务状态");
            if(t->speed_x10<10000000&&(t->speed_kind==1||t->speed_kind==3))
                snprintf(main,sizeof main,"%u.%u",(unsigned)t->speed_x10/10,(unsigned)t->speed_x10%10);
            if(t->output_tokens!=QG_UNKNOWN)snprintf(sub,sizeof sub,"本轮输出  %u token",(unsigned)t->output_tokens);
        }
#endif
        if(!top[0])strcpy(top,sd_locked()?"Mac 已锁定":"等待任务数据");
        hit(12,51,W-24,H-108,LAUNCH,14);
    }else{
        snprintf(top,sizeof top,"Mac   ·   %s",sd_channel());
        if(companion.link&&companion.ack_seq)snprintf(main,sizeof main,"%u.%u",(unsigned)companion.ack_us/1000,(unsigned)companion.ack_us/100%10);
        snprintf(sub,sizeof sub,"%s",companion.ack_seq?"最近一次指令往返":"等待指令回执");
        sd_tap(12,51,W-24,H-108,SD_OPEN+SD_CONNECTION);
    }
    left(p,18,17,W-110,F18,WHITE,top);
    left(p,18,middle-42,W-64,CLOCK,SD_MINT,main);
    left(p,20,middle+19,210,F14,DIM,codex?"token/s":"ms");
    sd_text(p,18,H-148,W-150,F14,WHITE,sub);
    button(W-112,H-103,84,36,"快捷台",SUN_ACT,SD_OPEN+SD_DECK,false);
}
static void sd_idle_draw(void){
    int scene=sd_scene;
    int ink=scene==SD_LOW_VIEW?0xD38766:WHITE;
    if(scene==SD_WEATHER_VIEW)sd_weather();
    else if(scene==SD_SONG_VIEW)sd_track();
    else if(scene==SD_CODE_VIEW||scene==SD_NET_VIEW)sd_stats(scene==SD_CODE_VIEW);
    else if(scene==SD_ALBUM_VIEW){
        const lv_image_dsc_t *f=sd_request_photo?qg_media_frame():NULL;
        image(root,0,0,f?f:desktop_wall());
        sd_photo_frame=media.frame;
        box(root,0,H-113,W,113,0,0x07142A,151);
        char t[16];sd_time(t,sizeof t);
        left(root,21,H-101,112,F24,WHITE,t);
        sd_text(root,133,H-94,W-147,F14,WHITE,f?"相册  ·  下一张":"桌面壁纸");
        sd_tap(0,54,W,H-165,SD_PHOTO_NEXT);
        sd_tap(0,H-109,W,58,SD_PHOTO_OPEN);
    }else sd_clock_face(scene);
    int x=W-18;
    char level[24];
    if(sys.battery>=0)snprintf(level,sizeof level,"%d%%",sys.battery);
    else strcpy(level,sys.external_power?"USB":"--");
    int w=wx_width(level,F14);
    if(sys.external_power){x-=24;sd_icon(root,x,14,SD_BOLT,ink);}
    x-=w+2;left(root,x,17,w+2,F14,ink,level);
    sd_icon(root,x-32,14,net.connected?SD_WIFI:SD_OFF,ink);
    sd_tap(W-123,0,123,47,SD_OPEN+SD_CONNECTION);
    bool smart=sd_prefs&SD_SMART;
    sd_icon(root,18,H-35,smart?SD_AUTO:SD_PIN,ink);left(root,48,H-32,50,F14,ink,smart?"智能":"固定");
    sd_tap(0,H-46,102,46,SD_TOGGLE+SD_SMART);
    sd_hot(W-59,H-44,SD_GEAR,ink,SD_OPEN+SD_OPTIONS);
    int v=W/2-44;
    for(int i=0;i<8;i++){
        int len=i==scene?15:5;box(root,v,H-33,len,5,3,ink,i==scene?255:110);v+=len+5;
    }
    sd_tap(W/2-53,H-52,106,29,SD_NEXT_PAGE);
    box(root,W/2-39,H-12,78,4,2,ink,220);
    hit(W/2-62,H-23,124,23,GO_HOME,0);
    sd_progress_update();
}
static unsigned sd_active_flag(int key){
    switch(key){
        case QG_CMD_PLAY:return QG_PLAYING;
        case QG_CMD_MIC:return QG_MIC;
        case QG_CMD_CAM:return QG_CAM;
        case QG_CMD_SHARE:return QG_SHARE;
        case QG_CMD_JOIN:return QG_MEETING;
        case QG_CMD_MUTE:return QG_MUTED;
        case QG_CMD_FOCUS:return QG_FOCUSED;
        case QG_CMD_DND:return QG_DND;
        default:return 0;
    }
}
static void sd_console(void){
    static const char *profiles[]={"常用","影音","会议"};
    sd_icon(root,14,12,sd_locked()?SD_LOCK:companion.link?SD_MAC:SD_OFF,companion.link?SD_MINT:DIM);
    left(root,43,15,55,F14,WHITE,sd_channel());sd_tap(0,0,85,45,SD_OPEN+SD_CONNECTION);
    int tw=land()?55:46,tx=W/2-3*tw/2+(land()?0:9);
    for(int i=0;i<3;i++){
        if(i==sd_profile)box(root,tx+i*tw,6,tw,33,11,0x34455D,255);
        mid(root,tx+i*tw,14,tw,F14,i==sd_profile?WHITE:DIM,profiles[i]);
        sd_tap(tx+i*tw,0,tw,45,SD_PROFILE+i);
    }
    sd_hot(W-54,1,SD_EDIT,WHITE,SD_EDIT_KEY);
    sd_ack_mark=sd_icon(root,W-76,11,SD_CHECK,SD_MINT);
    if(now_ms>=sd_success_until)lv_obj_set_hidden(sd_ack_mark,true);
    int cols=land()?4:2,cw=(W-18)/cols,ch=(H-124)/(8/cols);
    for(int i=0;i<8;i++){
        int x=13+(i%cols)*cw,y=48+i/cols*ch,k=sd_key(i);
        bool active_key=companion.flags&sd_active_flag(k),accent=active_key||(sd_profile==0&&i==0);
        int c=accent?INK:sd_keys[k].color;
        lv_obj_t *b=box(root,x,y,cw-8,ch-8,17,accent?sd_keys[k].color:0x233249,255);
        sd_icon(b,(cw-8)/2-12,(ch-8)/2-26,k==QG_CMD_PLAY&&active_key?SD_PAUSE:sd_keys[k].glyph,c);
        const char *name=sd_keys[k].title;
        if(active_key){
            if(k==QG_CMD_PLAY)name="暂停";
            if(k==QG_CMD_JOIN)name="退出会议";
            if(k==QG_CMD_MUTE)name="取消静音";
            if(k==QG_CMD_SHARE)name="停止共享";
        }
        mid(b,0,ch/2+3,cw-8,F14,accent?INK:WHITE,name);
        if(sd_wait&&k==sd_pending_id)box(b,cw-25,10,6,6,3,c,255);
        sd_tap(x,y,cw-8,ch-8,k);
    }
    int y=H-80,w=(W-34)/2;
    box(root,13,y,w,40,14,PANEL,255);
    sd_icon(root,20,y+8,companion.flags&QG_MUTED?SD_MUTE:SD_VOLUME,WHITE);
    sd_tap(11,y,39,40,QG_CMD_MUTE);
    sd_rail_x=55;sd_rail_w=w-80;
    box(root,sd_rail_x,y+17,sd_rail_w,5,3,0x485A71,255);
    int v=sd_slider_value>=0?sd_slider_value:companion.link?companion.volume:255;
    char val[8]="--";
    if(v<=100){
        int fill=sd_rail_w*v/100;
        sd_volume_fill=box(root,sd_rail_x,y+17,fill,5,3,SD_MINT,255);
        sd_volume_thumb=box(root,sd_rail_x+fill-5,y+14,11,11,6,SD_MINT,255);
        snprintf(val,sizeof val,"%d",v);
    }
    sd_volume_value=mid(root,w-23,y+11,34,F14,WHITE,val);
    sd_tap(50,y,w-42,40,SD_VOLUME_SET);
    int x=W-w-13;
    box(root,x,y,w,40,14,PANEL,255);
    if(land())sd_album(root,x+5,y+4,32);
    int ax=x+(land()?47:10);
    sd_text(root,ax,y+11,x+w-43-ax,F14,WHITE,companion.title[0]&&!sd_locked()?companion.title:"Mac 音乐");
    sd_tap(x,y,w-42,40,QG_CMD_MEDIA);
    sd_hot(x+w-43,y-1,companion.flags&QG_PLAYING?SD_PAUSE:SD_PLAY,SD_MINT,QG_CMD_PLAY);
    navigation_bar();
}
static void sd_header(const char *name){
    sd_hot(8,3,SD_LEFT,WHITE,SD_BACK);
    left(root,53,14,W-158,F18,WHITE,name);
}
static void sd_row(int i,int icon,int tint,const char *title,const char *detail,int key,int state,int total){
    int h=(H-62)/total,top=49+i*h;
    lv_obj_t *b=box(root,13,top,W-26,h-7,15,PANEL,255);
    int cy=(h-7)/2;
    sd_icon(b,13,cy-12,icon,tint);
    sd_text(b,48,cy-20,W-134,F14,WHITE,title);
    sd_text(b,48,cy+2,W-134,F14,DIM,detail);
    if(state>=0){
        box(b,W-79,cy-11,39,22,11,state?0x2CA38E:0x43516A,255);
        box(b,W-(state?59:76),cy-8,16,16,8,WHITE,255);
    }else sd_icon(b,W-66,cy-12,SD_RIGHT,DIM);
    sd_tap(13,top,W-26,h-7,key);
}
static void sd_modal(void){
    if(sd_view==SD_OPTIONS){
        sd_header("智能待机");
        sd_row(0,SD_AUTO,SD_MINT,"智能切换场景","跟随音乐和 Codex 状态",SD_TOGGLE+1,sd_prefs&1,4);
        sd_row(1,SD_BOLT,SD_GOLD,"接电时常亮",s->prefs.sleep_s?"按熄屏时间进入待机":"桌面闲置两分钟后待机",SD_TOGGLE+2,sd_prefs&2,4);
        sd_row(2,SD_MOON,SD_PURPLE,"夜间低亮","22:00 至 07:00",SD_TOGGLE+4,sd_prefs&4,4);
        sd_row(3,SD_LOCK,SD_BLUE,"锁屏隐藏详情","隐藏个人日程和通知",SD_TOGGLE+8,sd_prefs&8,4);
    }else if(sd_view==SD_CONNECTION){
        sd_header("连接与电量");
        char status[60];
        if(sys.battery<0)strcpy(status,sys.external_power?"USB 供电":"电量未知");
        else snprintf(status,sizeof status,"电量 %d%%   %s",sys.battery,sys.charging?"正在充电":sys.external_power?"已接电源":"电池供电");
        sd_row(0,SD_MAC,SD_BLUE,sd_channel(),companion.link?"已连接栖光伴侣":"打开 Mac 状态进行配对",SD_CONNECT,-1,4);
        sd_row(1,SD_COMMAND,SD_MINT,"Mac 快捷台",companion.flags&QG_CONTROL?"已允许控制":"在伴侣中开启快捷控制",SD_OPEN+SD_DECK,-1,4);
        sd_row(2,SD_BOLT,SD_GOLD,status,"显示与背光",SD_MANUAL,-1,4);
        sd_row(3,SD_AUTO,SD_PURPLE,"智能待机","选择场景与亮度策略",SD_OPEN+SD_OPTIONS,-1,4);
    }else if(sd_view==SD_NOTICES){
        sd_header("通知");
        button(W-213,7,75,32,sd_prefs&SD_QUIET?"勿扰中":"勿扰",SUN_ACT,SD_TOGGLE+16,false);
        button(W-133,7,78,32,"全部已读",SUN_ACT,SD_READ_ALL,false);
        sd_hot(W-49,2,SD_TRASH,WHITE,SD_CLEAR_NOTES);
        if(!sd_n)mid(root,0,H/2-13,W,F18,DIM,"暂无通知");
        for(int i=0;i<sd_n;i++){
            sd_note_t *n=&sd_notes[i];
            bool mask=sd_hidden()||(n->remote&&(!companion.link||!(companion.flags&QG_NOTIFY)));
            sd_row(i,mask?SD_LOCK:n->icon,n->seen?DIM:SD_MINT,mask?"内容已隐藏":n->title,
                mask?"仅解锁并连接时显示":n->detail,SD_READ+i,-1,3);
            if(!n->seen)box(root,W-37,60+i*((H-62)/3),7,7,4,SD_MINT,255);
        }
    }else if(sd_view==SD_CLIPS){
        sd_header("剪贴板");sd_hot(W-53,2,SD_TRASH,WHITE,QG_CMD_CLEAR);
        bool enabled=companion.link&&!sd_locked()&&(companion.flags&QG_CLIPS);
        if(!enabled||!companion.clip[0][0])mid(root,8,H/2-12,W-16,F14,DIM,enabled?"暂无记录":"请在 Mac 伴侣启用剪贴板同步");
        if(enabled)for(int i=0;i<3;i++)if(companion.clip[i][0]){
            sd_row(i,SD_COPY,SD_PURPLE,companion.clip[i],"点按复制到 Mac",SD_PICK+i,-1,3);
            sd_hot(W-99,53+i*((H-62)/3)+((H-62)/3-50)/2,SD_PIN,SD_GOLD,SD_PIN_ITEM+i);
        }
    }else if(sd_view==SD_KEY_EDIT){
        sd_header("快捷键布局");
        if(sd_key_index<0){
            for(int i=0;i<8;i++){
                int cols=land()?4:2,dx=(W-18)/cols,dy=(H-58)/(8/cols);
                int k=sd_key(i),x=13+(i%cols)*dx,y=49+(i/cols)*dy;
                lv_obj_t *b=box(root,x,y,dx-8,dy-8,15,PANEL,255);
                sd_icon(b,(dx-8)/2-12,dy/2-31,sd_keys[k].glyph,sd_keys[k].color);
                mid(b,0,dy/2+2,dx-8,F14,WHITE,sd_keys[k].title);
                sd_tap(x,y,dx-8,dy-8,300+i);
            }
        }else{
            const sd_key_t *k=sd_keys+sd_key_choice;
            sd_icon(root,W/2-12,H/2-63,k->glyph,k->color);
            mid(root,25,H/2-19,W-50,F24,WHITE,k->title);
            sd_hot(21,H/2-33,SD_LEFT,WHITE,SD_KEY_LEFT);sd_hot(W-63,H/2-33,SD_RIGHT,WHITE,SD_KEY_RIGHT);
            button(19,H-88,(W-46)/2,53,"跟随 Mac",SUN_ACT,SD_KEY_RESET,false);
            button((W+8)/2,H-88,(W-46)/2,53,"保存到设备",SUN_ACT,SD_KEY_SAVE,true);
        }
    }else{
        bool detail=sd_view==SD_DETAIL;
        const char *title=detail?sd_notes[sd_detail].title:sd_confirm==SD_CLEAR_NOTES?"清空通知":sd_confirm==QG_CMD_CLEAR?"清空剪贴板":sd_keys[sd_confirm].title;
        const char *hint=detail?sd_notes[sd_detail].detail:sd_confirm==SD_CLEAR_NOTES?"清除设备上的通知记录":sd_confirm==QG_CMD_CLEAR?"清除未置顶的同步记录":"在已配对的 Mac 上执行此操作";
        lv_obj_t *sheet=box(root,15,41,W-30,H-82,22,PANEL,255);
        sd_text(sheet,18,23,W-66,F24,WHITE,title);
        lv_obj_t *body=left(sheet,19,67,W-68,F14,DIM,hint);
        lv_obj_set_height(body,H-244);lv_label_set_long_mode(body,LV_LABEL_LONG_DOT);
        int bw=(W-76)/2;
        button(32,H-108,bw,44,detail?"关闭":"取消",SUN_ACT,SD_CANCEL,false);
        button(W-32-bw,H-108,bw,44,detail?"打开":"确认",SUN_ACT,SD_DO,true);
    }
}
static void sd_draw(void){
    sd_progress=sd_position=sd_ack_mark=sd_volume_fill=sd_volume_thumb=sd_volume_value=NULL;
    if(sd_view==SD_IDLE)sd_idle_draw();
    else if(sd_view==SD_DECK)sd_console();
    else sd_modal();
}
