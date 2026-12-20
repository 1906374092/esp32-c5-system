// Three user pages share the shell's wallpaper, task switcher and RGB565 cache.
// The editor operates on a 17-byte draft. No application is started just to draw a tile.
#ifdef ESP_PLATFORM
#include "nvs.h"
#endif

static void press_clear(void);
static void widget_route(int kind);
static int widget_unread(void);
enum {
    WA_EDIT=10,WA_CANCEL,WA_SAVE,WA_ADD,WA_REPLACE,WA_REMOVE,WA_EXCHANGE,WA_PAGE,
    WA_BACK,WA_MORE,WA_OK,WA_ALERT,WA_TIME,WA_SIZE=30,WA_PICK=40,WA_DOCK=70
};
enum { WG_GRID, WG_LIBRARY, WG_FULL };
enum { WG_AQUA=0x79EDD5, WG_BLUE=0x9CC6FF, WG_LILAC=0xCEB9FF, WG_PEACH=0xFFC496 };
static const struct { const char *name; int icon,ink,bg; } wg_meta[WG_COUNT]={
    {"天气",SD_SUN,0xFFDB91,0x3C699E}, {"日历",SD_CALENDAR,WG_LILAC,0x332E50},
    {"Mac 状态",SD_MAC,WG_BLUE,0x233C5E}, {"专注",SD_FOCUS,WG_PEACH,0x4C3331},
    {"Codex",SD_CODE,WG_AQUA,0x183E3D}, {"相册",SD_PHOTO,WG_BLUE,0x293F61},
    {"音乐",SD_MUSIC,0xFFB3C6,0x523240}, {"服务",SD_SERVER,WG_AQUA,0x213449},
    {"剪贴板",SD_CLIP,WG_LILAC,0x2A3452}, {"音量",SD_VOLUME,WG_BLUE,0x243652},
    {"通知",SD_BELL,WG_PEACH,0x333348}, {"设备电量",SD_BOLT,WG_AQUA,0x183C3C}
};
static const char *const wg_pages[]={"桌面","日常","开发","生活"};
static const int wg_dock[]={WG_DECK,WG_MUSIC,WG_CODE,WG_CLIP,WG_IDLE};
static wg_config_t wg_config;
static wg_layout_t wg_draft;
static int wg_chosen,wg_mode,wg_libpage,wg_shrink,wg_drag;
static bool wg_replace,wg_swapping,wg_held;
static int64_t wg_poll_at;
static lv_obj_t *wg_marker;
typedef struct { char main[44],sub[100]; unsigned plot; } wg_value_t;
typedef struct {
    uint32_t revision,net_revision;
    int unread;
    bool locked,live;
    wg_value_t values[WG_CAPACITY];
} wg_state_t;
static EXT_RAM_BSS_ATTR wg_state_t wg_pages_state[WG_PAGES];
static wg_state_t *wg_state(void){return &wg_pages_state[widget_page-1];}
static bool wg_streaming(void){
#ifdef QG_HOST_PULSE
    return pulse.link!=0;
#else
    return false;
#endif
}
static bool wg_overlay(int kind){return (kind==WG_MAC || kind==WG_CODE) && wg_streaming();}
static struct {
    lv_obj_t *card,*value,*detail,*graph;
    int x,y,w,h;
} wg_object[WG_CAPACITY];

static const wg_layout_t *wg_layout(void)
{
    return widget_editing?&wg_draft:&wg_config.page[widget_page-1];
}
static void widgets_leave(void)
{
    widget_editing=wg_swapping=wg_held=false;
    wg_mode=WG_GRID;wg_drag=-1;wg_marker=NULL;
    memset(wg_object,0,sizeof wg_object);
}
static void widgets_init(void)
{
    widgets_leave();
    wg_config=wg_defaults;
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if(nvs_open_from_partition("qg_prefs","qiguang",NVS_READONLY,&h)==ESP_OK){
        wg_config_t saved;
        size_t len=sizeof saved;
        if(nvs_get_blob(h,"widgets",&saved,&len)==ESP_OK && len==sizeof saved && wg_config_valid(&saved))
            wg_config=saved;
        nvs_close(h);
    }
#endif
}
static bool wg_save(void)
{
    wg_config_t next=wg_config;
    next.page[widget_page-1]=wg_draft;
    if(!wg_config_valid(&next))return false;
    if(!memcmp(&next,&wg_config,sizeof next))return true;
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if(nvs_open_from_partition("qg_prefs","qiguang",NVS_READWRITE,&h)!=ESP_OK)return false;
    bool ok=nvs_set_blob(h,"widgets",&next,sizeof next)==ESP_OK&&nvs_commit(h)==ESP_OK;
    nvs_close(h);
    if(!ok)return false;
#endif
    wg_config=next;
    ++wg_state()->revision;
    return true;
}
static void widgets_goto(int n)
{
    widgets_leave();
    widget_page=(n+WG_PAGES+1)%(WG_PAGES+1);
    notice=NULL;
    draw();
}

static bool wg_locked(void)
{
#ifdef QG_HOST_PULSE
    if(pulse.link&&(pulse.data.flags&2u))return true;
#endif
    return sd_locked();
}
static void wg_read(wg_tile_t tile,wg_value_t *v)
{
    int id=tile.kind;
    memset(v,0,sizeof *v);
    switch(id){
    case WG_WEATHER:case WG_DATE:return; // Service revisions invalidate both cards together.
    case WG_FOCUS:
        time_text(v->main,sizeof v->main,shell_focus_seconds(s,now_ms));
        strcpy(v->sub,s->focus_state==FOCUS_RUNNING?"专注中":s->focus_state==FOCUS_PAUSED?"已暂停":"轻点开始");
        return;
    case WG_BATTERY:
        if(sys.battery>=0)snprintf(v->main,sizeof v->main,"%d%%",sys.battery);
        else strcpy(v->main,"--");
        strcpy(v->sub,sys.charging?"正在充电":"设备电量");
        return;
    case WG_PHOTO:
        snprintf(v->main,sizeof v->main,"%d 张",media.count);
        return;
    case WG_NOTICES:
        snprintf(v->main,sizeof v->main,"%d 条",widget_unread());
        strcpy(v->sub,"未读通知");return;
    default:break;
    }
    if(wg_locked()){strcpy(v->main,"已锁定");return;}
    strcpy(v->main,"已离线");
#ifdef QG_HOST_PULSE
    if(id==WG_MAC||id==WG_CODE){
        if(!pulse.link)return;
        if(id==WG_MAC){
            if(pulse.data.cpu<=100)snprintf(v->main,sizeof v->main,"%u%%",(unsigned)pulse.data.cpu);
            else strcpy(v->main,"--");
            if(tile.size==4&&pulse.data.mem_used_mib!=QG_UNKNOWN&&pulse.data.mem_total_mib!=QG_UNKNOWN)
                snprintf(v->sub,sizeof v->sub,"内存 %u / %u MB",(unsigned)pulse.data.mem_used_mib,(unsigned)pulse.data.mem_total_mib);
            if(tile.size>1)v->plot=curve_revision(QG_CPU_CHART);
        }else{
            const qg_task_t *t=&pulse.data.task[0];
            bool event=t->speed_kind==3&&pulse.data.interval_ms[0]&&pulse.data.interval_ms[0]!=QG_UNKNOWN;
            bool live=t->speed_kind==1&&t->state==1;
            if(t->id&&t->id!=QG_UNKNOWN&&t->speed_x10<10000000u&&(event||live||t->speed_kind==2)){
                snprintf(v->main,sizeof v->main,"%u.%u",(unsigned)(t->speed_x10/10),(unsigned)(t->speed_x10%10));
                strcpy(v->sub,live?"实时 token/s":event?"区间 token/s":"平均 token/s");
            }else strcpy(v->main,t->state==5?"已完成":"等待中");
            if(tile.size>1)v->plot=curve_revision(QG_SPEED_CHART);
        }
        return;
    }
#endif
    if(!companion.link)return;
    switch(id){
    case WG_MUSIC:
        strcpy(v->main,companion.title[0]?companion.title:"Mac 音乐");
        strcpy(v->sub,companion.artist[0]?companion.artist:(companion.flags&QG_PLAYING)?"正在播放":"未播放");
        break;
    case WG_SERVER:
        if(companion.ack_us && companion.ack_status==QG_ACK_OK)
            snprintf(v->main,sizeof v->main,"%u ms",(unsigned)((companion.ack_us+500)/1000));
        else strcpy(v->main,companion.link==1?"USB":"Wi-Fi");
        strcpy(v->sub,companion.link==1?"USB · Mac 伴侣":"Wi-Fi · Mac 伴侣");break;
    case WG_CLIP:
        if(!(companion.flags&QG_CLIPS))strcpy(v->main,"未开启");
        else {
            int count=0;
            for(int i=0;i<3;i++)count+=companion.clip[i][0]!=0;
            snprintf(v->main,sizeof v->main,"%d 条",count);
        }
        strcpy(v->sub,"来自 Mac");break;
    case WG_VOLUME:
        if(companion.flags&QG_MUTED)strcpy(v->main,"静音");
        else if(companion.volume<=100)snprintf(v->main,sizeof v->main,"%u%%",companion.volume);
        else strcpy(v->main,"--");
        strcpy(v->sub,"Mac 输出");break;
    default:break;
    }
}
static uint32_t widgets_cache_key(void)
{
    const wg_layout_t *l=wg_layout();
    wg_state_t *cache=wg_state();
    bool locked=wg_locked(),live=wg_streaming();
    int unread=widget_unread();
    bool changed=cache->net_revision!=net.revision || cache->locked!=locked ||
                 cache->unread!=unread || cache->live!=live;
    cache->net_revision=net.revision;cache->locked=locked;cache->unread=unread;cache->live=live;
    for(int i=0;i<l->count;i++){
        wg_value_t v;wg_read(l->tile[i],&v);
        if(memcmp(&v,&cache->values[i],sizeof v)){
            cache->values[i]=v;
            if(!wg_overlay(l->tile[i].kind))changed=true;
        }
    }
    if(changed)++cache->revision;
    return cache->revision;
}
static void widgets_poll(bool clock_changed)
{
    if(widget_page<1||page!=HOME)return;
    wg_state_t *cache=wg_state();
    if(widget_editing){if(wg_mode!=WG_LIBRARY&&cache->locked!=wg_locked())draw();return;}
    if(clock_changed || wg_locked()!=cache->locked || cache->net_revision!=net.revision ||
       cache->live!=wg_streaming()){
        draw();return;
    }
    if(now_ms<wg_poll_at)return;
    wg_poll_at=now_ms+500;
    int unread=widget_unread();
    if(cache->unread!=unread){
        if(showing_snapshot){draw();return;}
        cache->unread=unread;
        lv_obj_set_style_bg_opa(wg_marker,unread?255:0,0);
        ++cache->revision;
    }
    const wg_layout_t *l=wg_layout();
    for(int i=0;i<l->count;i++){
        wg_value_t v;wg_read(l->tile[i],&v);
        const wg_value_t *old=&cache->values[i];
        if(!memcmp(old,&v,sizeof v))continue;
        bool live=wg_overlay(l->tile[i].kind);
        if(showing_snapshot&&!live){draw();return;}
        if(wg_object[i].value && strcmp(old->main,v.main))lv_label_set_text(wg_object[i].value,v.main);
        if(wg_object[i].detail && strcmp(old->sub,v.sub))lv_label_set_text(wg_object[i].detail,v.sub);
        if(wg_object[i].graph && old->plot!=v.plot)lv_obj_invalidate(wg_object[i].graph);
        cache->values[i]=v;
        if(!live)++cache->revision;
    }
}

static void wg_icon(lv_obj_t *p,int x,int y,int glyph,int ink,int size)
{
    lv_obj_t *symbol=sd_icon(p,x,y,glyph,ink);
    lv_image_set_pivot(symbol,0,0);
    lv_image_set_scale(symbol,(size*256+12)/24);
}
static void wg_weather(lv_obj_t *p,int w,int h,int size)
{
    const qg_weather_t *f=&net.weather;
    int sky=f->valid?wx_condition(f->condition,sys.rtc_valid?sys.local.tm_hour:-1):WX_CLOUD;
    bool night=sky==WX_NIGHT;
    bool big=size==4;
    int inset=big?15:11;
    lv_obj_set_style_bg_color(p,col(night?0x253766:0x4F87BF),0);
    lv_obj_set_style_bg_grad_color(p,col(night?0x14233E:0x224571),0);
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_VER,0);
    if(size>1){
        int cx=w-(big?48:38),cy=big?57:47;
        int glow=night?0x4F6397:0x91BDEA;
        box(p,cx-29,cy-29,58,58,29,glow,69);
        box(p,cx-23,cy-23,46,46,23,glow,101);
        box(p,cx-16,cy-16,32,32,16,night?0xD5E4FE:0xFFDC92,255);
        if(night)box(p,cx-8,cy-19,28,28,14,0x516C9F,255);
        if(sky!=WX_SUN&&sky!=WX_NIGHT){
            int cloud=sky==WX_CLOUD?0xD7EBFF:0xB2C8E6;
            box(p,cx-32,cy+8,50,14,7,cloud,255);
            box(p,cx-26,cy+1,19,19,10,cloud,255);
            box(p,cx-13,cy-5,27,27,14,cloud,255);
        }
    }
    char buf[112];
    if(f->valid){
        bool stale=f->cached||!net.connected;
        snprintf(buf,sizeof buf,"%s%s%s%s",stale?"缓存 · ":"",f->city[0]?f->city:"天气",
                 size>1?" · ":"",size>1?f->condition:"");
    }else strcpy(buf,"天气");
    sd_text(p,inset,10,w-inset-(size>1?69:6),F14,WHITE,buf);
    if(f->valid){
        snprintf(buf,sizeof buf,"%d°",f->current);
        sd_text(p,inset-1,big?33:h-46,w-(size>1?86:11),big?CLOCK:&lv_font_montserrat_32,WHITE,buf);
        if(big){
            int y=h-77;
            for(int i=0;i<4;i++){
                int cx=9+(w-18)*(2*i+1)/8;
                int hour=atoi(f->hourly[i].time);
                snprintf(buf,sizeof buf,"%02d 时",hour);
                mid(p,cx-25,y,50,F14,0xE2F3FF,buf);
                image(p,cx-16,y+17,&wx_sprites[wx_condition(f->hourly[i].condition,hour)]);
                snprintf(buf,sizeof buf,"%d°",f->hourly[i].temp);
                mid(p,cx-26,y+47,52,F14,WHITE,buf);
            }
        }
    }else{
        sd_text(p,inset,big?60:h-39,w-inset-7,F18,WHITE,f->busy?"更新中":"暂无预报");
        if(big)sd_text(p,inset,h-40,w-inset*2,F14,WHITE,net.connected?"点按查看天气":"请先连接 Wi-Fi");
    }
}
static void wg_date(lv_obj_t *p,int w,int h,int size)
{
    static const char *const days[]={"周日","周一","周二","周三","周四","周五","周六"};
    char buf[20];
    wg_icon(p,12,10,SD_CALENDAR,WG_LILAC,16);
    sd_text(p,34,9,w-38,F14,WG_LILAC,sys.rtc_valid?days[clamp(sys.local.tm_wday,0,6)]:"日历");
    if(sys.rtc_valid)snprintf(buf,sizeof buf,"%d",sys.local.tm_mday);
    else strcpy(buf,"--");
    sd_text(p,13,size==4?47:h-47,65,size==4?CLOCK:&lv_font_montserrat_32,WHITE,buf);
    if(size==1)return;
    if(sys.rtc_valid){
        snprintf(buf,sizeof buf,"%d 月",sys.local.tm_mon+1);
        label(p,w-76,9,62,F14,WG_LILAC,LV_TEXT_ALIGN_RIGHT,buf);
    }
    const qg_event_t *next=NULL;
    for(int j=0;j<net.event_count;j++)if(!net.events[j].done){next=&net.events[j];break;}
    int x=size==4?92:70,y=size==4?57:h-46;
    box(p,x,y,2,34,1,WG_LILAC,255);
    bool hide=wg_locked();
    sd_text(p,x+10,y-2,w-x-17,F14,WG_LILAC,!hide&&next?next->time:"今天");
    sd_text(p,x+10,y+17,w-x-18,F14,WHITE,hide?"已锁定":next?next->title:"暂无安排");
    if(size==4)sd_text(p,14,h-35,w-28,F14,WG_LILAC,"查看今日日程");
}
#ifdef QG_HOST_PULSE
static void wg_curve(lv_event_t *event)
{
    int id=(int)(intptr_t)lv_event_get_user_data(event);
    if(!pulse.link||wg_locked())return;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(event),&a);
    const uint32_t *values=id==WG_MAC?cpu_history+40:speed_history+10;
    uint32_t max=100;
    if(id==WG_CODE)for(int j=0;j<20;j++)if(values[j]!=QG_UNKNOWN&&values[j]>max)max=values[j];
    int x0=-1,y0=0;
    for(int j=0;j<20;j++){
        if(values[j]==QG_UNKNOWN){x0=-1;continue;}
        int x=a.x1+1+(a.x2-a.x1-2)*j/19;
        int y=a.y2-1-(int)((uint64_t)values[j]*(a.y2-a.y1-2)/max);
        if(x0>=0)graph_line(lv_event_get_layer(event),x0,y0,x,y,2,wg_meta[id].ink,255);
        x0=x;y0=y;
    }
}
#endif
static void wg_content(int i,int id,int size)
{
    lv_obj_t *p=wg_object[i].card;
    int w=wg_object[i].w,h=wg_object[i].h;
    const wg_value_t *v=&wg_state()->values[i];
    if(id==WG_WEATHER){wg_weather(p,w,h,size);return;}
    if(id==WG_DATE){wg_date(p,w,h,size);return;}
    if(id==WG_PHOTO){
        // Reuse the pinned photo wallpaper or built-in landscape, never decode SD photos on HOME.
        const lv_image_dsc_t *picture=media.has_wall?qg_media_wall(true):NULL;
        if(!picture)picture=&walls[0];
        int zoom=(w*256+479)/480;
        if(zoom<(h*256+319)/320)zoom=(h*256+319)/320;
        lv_obj_set_style_clip_corner(p,true,0);
        lv_obj_t *pic=image(p,(w-480*zoom/256)/2,(h-320*zoom/256)/2,picture);
        lv_image_set_pivot(pic,0,0);lv_image_set_scale(pic,zoom);
        box(p,0,h-40,w,40,0,0x122843,146);
        wg_icon(p,11,h-29,SD_PHOTO,WHITE,18);
        wg_object[i].value=sd_text(p,34,h-29,w-40,F14,WHITE,v->main);
        return;
    }
    if(id==WG_MUSIC&&size>1){
        int side=size==4?82:60,x=side+23,y=(h-side)/2;
        sd_album(p,12,y,side);
        wg_object[i].value=sd_text(p,x,h/2-20,w-x-10,F18,WHITE,v->main);
        wg_object[i].detail=sd_text(p,x,h/2+5,w-x-10,F14,0xF7CFDA,v->sub);
        return;
    }
    int ink=wg_meta[id].ink;
    const char *title=id==WG_MAC?"Mac":id==WG_BATTERY?"电量":wg_meta[id].name;
    wg_icon(p,11,10,wg_meta[id].icon,ink,17);
    sd_text(p,34,9,w-39,F14,ink,title);
    int top=size==4?51:h-42;
    bool spark=size>1&&(id==WG_MAC||id==WG_CODE);
    int width=spark?w-102:w-20;
    const lv_font_t *f=F24;
    if(id==WG_FOCUS&&size==1){f=F18;top=h-36;width=w-38;}
    if(id==WG_MUSIC)f=F18;
    wg_object[i].value=sd_text(p,11,top,width,f,WHITE,v->main);
    if(id==WG_FOCUS){
        int d=size==1?22:34;
        int cx=w-d-9,cy=top+(f->line_height-d)/2;
        outline(p,cx,cy,d,d,d/2,ink,2);
        wg_icon(p,cx+(d-12)/2,cy+(d-12)/2,s->focus_state==FOCUS_RUNNING?SD_PAUSE:SD_PLAY,ink,12);
    }
    if(spark){
#ifdef QG_HOST_PULSE
        lv_obj_t *graph=box(p,w-90,top+1,76,26,0,BG,0);
        lv_obj_add_event_cb(graph,wg_curve,LV_EVENT_DRAW_MAIN,(void*)(intptr_t)id);
        wg_object[i].graph=graph;
#endif
        if(size==2&&id==WG_CODE)wg_object[i].detail=sd_text(p,w-117,9,107,F14,ink,v->sub);
        if(size==2&&id==WG_MAC)label(p,w-82,9,68,F14,ink,LV_TEXT_ALIGN_RIGHT,"CPU");
    }
    if(size==4)wg_object[i].detail=sd_text(p,12,h-36,w-24,F14,ink,v->sub);
}

// Recreate only the moving contents over a restored RGB565 page. Mask the
// old interior completely while preserving its original antialiased corners.
static void widgets_restore_live(void)
{
    memset(wg_object,0,sizeof wg_object);
    if(!wg_streaming())return;
    const wg_layout_t *l=wg_layout();
    int cols=land()?4:2,cw=(W-18)/cols,ch=land()?96:88;
    uint8_t pos[WG_CAPACITY];
    if(!wg_pack(l,cols,pos))return;
    for(int i=0;i<l->count;i++){
        int id=l->tile[i].kind,size=l->tile[i].size;
        if(!wg_overlay(id))continue;
        int x=13+pos[i]%cols*cw,y=43+pos[i]/cols*ch;
        int w=cw*(size==1?1:2)-8,h=ch*(size==4?2:1)-8;
        lv_obj_t *p=box(root,x,y,w,h,0,BG,0);
        box(p,7,6,w-14,h-12,0,wg_meta[id].bg,255);
        wg_content(i,id,size);
    }
}
static void wg_tap(int x,int y,int w,int h,int arg)
{
    hit(x,y,w,h,WIDGET_ACT,arg);
}
static void wg_btn(int x,int y,int w,int h,const char *name,int action,int ink,int bg)
{
    if(bg)box(root,x+2,y+3,w-4,h-6,12,bg,255);
    mid(root,x,y+(h-F14->line_height)/2,w,F14,ink,name);
    wg_tap(x,y,w,h,action);
}
static void wg_header(void)
{
    if(widget_editing){
        wg_btn(5,0,62,42,"取消",WA_CANCEL,DIM,0);
        if(wg_swapping)mid(root,65,12,W-130,F14,WG_AQUA,"点选另一个组件");
        else wg_btn((W-116)/2,1,116,40,"+ 添加组件",WA_ADD,WHITE,SOFT);
        wg_btn(W-67,0,62,42,"完成",WA_SAVE,WG_AQUA,0);
        return;
    }
    clock_value=left(root,16,9,62,F18,WHITE,"");
    left(root,79,11,50,F14,0xD3E0F4,wg_pages[widget_page]);
    wg_tap(4,0,109,42,WA_TIME);
    int cx=W/2-25;
    for(int j=0;j<=WG_PAGES;j++){
        int n=widget_page==j?16:5;
        box(root,cx,18,n,5,3,WHITE,n==16?255:115);cx+=n+6;
    }
    wg_tap((W-82)/2,0,82,42,WA_PAGE);
    wg_icon(root,W-83,10,SD_BELL,WHITE,20);
    wg_marker=box(root,W-68,8,7,7,4,CORAL,wg_state()->unread?255:0);
    wg_icon(root,W-40,10,SD_EDIT,WHITE,20);
    wg_tap(W-96,0,44,42,WA_ALERT);
    wg_tap(W-51,0,49,42,WA_EDIT);
}
static void wg_toolbar(void)
{
    if(widget_editing){
        int y=H-82;
        box(root,10,y,W-20,72,18,0x19263C,255);
        if(!wg_draft.count){wg_btn(W/2-75,y+13,150,46,"选择小组件",WA_ADD,WG_AQUA,SOFT);return;}
        const char *const sizes[]={"小","中","大"};
        for(int i=0;i<3;i++){
            bool current=wg_draft.tile[wg_chosen].size==(1<<i);
            wg_btn(16+i*42,y+14,42,44,sizes[i],WA_SIZE+i,current?WG_AQUA:WHITE,current?0x365468:0);
        }
        const char *const labels[]={"换位","替换","移除"};
        int width=land()?78:54;
        for(int i=0;i<3;i++)
            wg_btn(W-14-(3-i)*width,y+14,width,44,i==0&&wg_swapping?"取消":labels[i],
                   i==0?WA_EXCHANGE:i==1?WA_REPLACE:WA_REMOVE,
                   i==2?CORAL:i==0&&wg_swapping?WG_AQUA:WHITE,i==0&&wg_swapping?0x184341:0);
        return;
    }
    navigation_bar();
    static const int glyphs[]={SD_COMMAND,SD_MUSIC,SD_CODE,SD_CLIP,SD_DAWN};
    static const int from[]={0x5598FF,0xFF889C,0x2CCFB2,0xBA97FF,0xFFBC73};
    static const int to[]={0x3C54C8,0xDA334F,0x07846C,0x7740D2,0xEB6552};
    bool has_control=shell_installed(s,APP_MAC_CONTROL)&&!shell_hidden(s,APP_MAC_CONTROL) &&
                     qg_installed.item[APP_MAC_CONTROL].route==QG_NATIVE_ROUTE;
    int start=has_control?0:1;
    for(int i=start;i<5;i++){
        int cx=13+(W-26)*(2*(i-start)+1)/(2*(5-start));
        lv_obj_t *b=box(root,cx-18,H-81,37,37,12,from[i],255);
        lv_obj_set_style_bg_grad_color(b,col(to[i]),0);
        lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_VER,0);
        sd_icon(b,6,6,glyphs[i],WHITE);
        wg_tap(cx-25,H-87,50,45,WA_DOCK+i);
    }
}
static void wg_library(void)
{
    box(root,0,0,W,H,0,BG,255);
    sd_icon(root,14,13,SD_LEFT,WHITE);wg_tap(2,1,48,48,WA_BACK);
    left(root,56,15,W-194,F18,WHITE,wg_replace?"替换组件":"添加组件");
    wg_btn(W-130,3,120,44,wg_libpage?"2/2   上一页":"1/2   下一页",WA_MORE,WHITE,SOFT);
    int cols=land()?4:2,rows=8/cols,cw=(W-18)/cols,ch=(H-55)/rows;
    for(int i=0;i<8;i++){
        int id=wg_libpage*8+i;if(id>=WG_COUNT)break;
        int x=13+cw*(i%cols),y=52+ch*(i/cols),w=cw-8,h=ch-8;
        lv_obj_t *p=box(root,x,y,w,h,17,PANEL,255);
        lv_obj_t *b=box(p,(w-40)/2,h/2-34,40,40,13,wg_meta[id].bg,255);
        sd_icon(b,8,8,wg_meta[id].icon,wg_meta[id].ink);
        mid(p,0,h/2+13,w,F14,WHITE,wg_meta[id].name);
        wg_tap(x,y,w,h,WA_PICK+id);
    }
}
static void wg_full(void)
{
    int w=land()?340:294,x=(W-w)/2,y=(H-176)/2;
    box(root,0,0,W,H,0,0x050A15,175);
    box(root,x,y,w,176,22,0x1E2D43,255);
    left(root,x+18,y+18,w-36,F18,WHITE,"当前桌面已满");
    bool shrink=wg_shrink>=0;
    int i=shrink?wg_shrink:wg_chosen;
    char text[110];
    snprintf(text,sizeof text,shrink?"添加时将「%s」缩小一档":"可替换选中的「%s」",wg_meta[wg_draft.tile[i].kind].name);
    left(root,x+18,y+59,w-36,F14,0xC6D4E9,text);
    target_count=0;
    wg_btn(x+12,y+112,w/2-18,48,"取消",WA_BACK,WHITE,SOFT);
    wg_btn(x+w/2+2,y+112,w/2-16,48,shrink?"缩小并添加":"替换组件",WA_OK,0x0B3438,WG_AQUA);
}
static void widgets_draw(void)
{
    if(wg_mode==WG_LIBRARY){wg_library();return;}
    (void)widgets_cache_key();
    wg_header();
    const wg_layout_t *l=wg_layout();
    int cols=land()?4:2,cw=(W-18)/cols,ch=land()?96:88;
    uint8_t pos[WG_CAPACITY];
    if(!wg_pack(l,cols,pos))return;
    unsigned occupied=0;
    for(int i=0;i<l->count;i++){
        int id=l->tile[i].kind,size=l->tile[i].size;
        int x=13+pos[i]%cols*cw,y=43+pos[i]/cols*ch;
        int w=cw*(size==1?1:2)-8,h=ch*(size==4?2:1)-8;
        lv_obj_t *p=box(root,x,y,w,h,17,wg_meta[id].bg,255);
        wg_object[i]=(typeof(wg_object[0])){.x=x,.y=y,.w=w,.h=h,.card=p};
        wg_content(i,id,size);
        if(widget_editing&&i==wg_chosen)outline(p,0,0,w,h,17,WG_AQUA,3);
        wg_tap(x,y,w,h,i);
        occupied|=(size==4?(3u|3u<<cols):size==2?3u:1u)<<pos[i];
    }
    if(widget_editing)for(int i=0;i<8;i++)if(!(occupied&(1u<<i))){
        int x=13+i%cols*cw,y=43+i/cols*ch;
        box(root,x,y,cw-8,ch-8,17,0x314362,139);
        sd_icon(root,x+cw/2-16,y+ch/2-16,SD_PLUS,0xD0E2FF);
        wg_tap(x,y,cw-8,ch-8,WA_ADD);
    }
    wg_toolbar();
    if(wg_mode==WG_FULL)wg_full();
}

static void wg_begin(int i)
{
    wg_draft=*wg_layout();widget_editing=true;
    wg_chosen=i;wg_mode=WG_GRID;wg_swapping=false;wg_drag=-1;
    notice=NULL;draw();
}
static void wg_launch(int kind)
{
    switch(kind){
    case WG_WEATHER:open_app(APP_WEATHER);break;
    case WG_DATE:open_app(APP_SCHEDULE);break;
    case WG_MAC:open_app(13);break;
    case WG_FOCUS:open_app(APP_FOCUS);break;
    case WG_CODE:open_app(14);break;
    case WG_PHOTO:open_app(APP_PHOTOS);break;
    case WG_VOLUME:widget_route(WG_DECK);break;
    default:widget_route(kind);break;
    }
}
static void widgets_action(int arg)
{
    if(!widget_page||page!=HOME)return;
    notice=NULL;
    if(!widget_editing){
        if(arg>=0&&arg<wg_layout()->count)wg_launch(wg_layout()->tile[arg].kind);
        else if(arg>=WA_DOCK&&arg<WA_DOCK+5)wg_launch(wg_dock[arg-WA_DOCK]);
        else if(arg==WA_PAGE)widgets_goto(widget_page+1);
        else if(arg==WA_TIME){origin=HOME;go(TIME_VIEW);}
        else if(arg==WA_ALERT)widget_route(WG_NOTICES);
        else if(arg==WA_EDIT)wg_begin(0);
        return;
    }
    if(arg>=0&&arg<wg_draft.count){
        if(wg_swapping)wg_swap(&wg_draft,wg_chosen,arg);
        wg_chosen=arg;wg_swapping=false;
    }else if(arg>=WA_SIZE&&arg<WA_SIZE+3){
        wg_swapping=false;
        if(!wg_resize(&wg_draft,wg_chosen,1<<(arg-WA_SIZE))){
            message("空间不足，请先缩小其他组件");return;
        }
    }else if(arg>=WA_PICK&&arg<WA_PICK+WG_COUNT){
        if(!wg_insert(&wg_draft,arg-WA_PICK,wg_shrink,wg_replace?wg_chosen:-1)){
            message("此布局无法放下该组件");return;
        }
        if(!wg_replace)wg_chosen=wg_draft.count-1;
        wg_mode=WG_GRID;
    }else switch(arg){
    case WA_CANCEL:widgets_leave();break;
    case WA_SAVE:
        if(!wg_save()){message("保存失败，布局仍可编辑");return;}
        widgets_leave();break;
    case WA_BACK:wg_mode=WG_GRID;break;
    case WA_MORE:wg_libpage^=1;break;
    case WA_REMOVE:
        wg_remove(&wg_draft,wg_chosen);wg_swapping=false;
        if(wg_chosen>=wg_draft.count)wg_chosen=wg_draft.count?wg_draft.count-1:0;
        break;
    case WA_EXCHANGE:
        if(wg_draft.count<2){message("再添加一个组件即可换位");return;}
        wg_swapping=!wg_swapping;
        break;
    case WA_ADD:case WA_REPLACE:
        wg_swapping=false;wg_replace=arg==WA_REPLACE;wg_libpage=0;
        wg_shrink=wg_replace?-1:wg_space(&wg_draft,wg_chosen);
        wg_mode=wg_shrink==-1?WG_LIBRARY:WG_FULL;break;
    case WA_OK:wg_replace=wg_shrink==-2;wg_mode=WG_LIBRARY;break;
    default:return;
    }
    draw();
}
static void widgets_hold(void)
{
    if(!widget_editing&&pressed&&!consumed&&active.op==WIDGET_ACT&&active.arg>=0&&
       active.arg<wg_layout()->count&&now_ms-since>=440){
        wg_held=true;wg_begin(active.arg);
    }
}
static bool widgets_pointer(bool down,int x,int y)
{
    if(consumed)return false;
    int dx=x-grab_x,dy=y-grab_y,ax=abs(dx),ay=abs(dy);
    if(!widget_editing){
        if((ax>9||ay>9)&&active.op==WIDGET_ACT){press_clear();active.op=NONE;}
        if(!down&&ax>ay&&ax>=40){widgets_goto(widget_page+(dx<0?1:-1));return true;}
        return false;
    }
    if(wg_mode!=WG_GRID){
        if(!down&&ax>ay&&ax>=40){widgets_action(wg_mode==WG_LIBRARY?WA_MORE:WA_BACK);return true;}
        return !down&&(ax>=14||ay>=14);
    }
    if(active.op==WIDGET_ACT&&active.arg>=0&&active.arg<wg_draft.count){
        int i=active.arg;
        if(down&&(wg_drag>=0||ax>9||ay>9)){
            if(wg_drag<0){
                press_clear();notice=NULL;wg_swapping=false;
                wg_drag=wg_chosen=i;
                lv_obj_move_foreground(wg_object[i].card);
            }
            int px=clamp(wg_object[i].x+dx,0,W-wg_object[i].w);
            int py=clamp(wg_object[i].y+dy,42,H-88-wg_object[i].h);
            lv_obj_set_pos(wg_object[i].card,px,py);
            return true;
        }
        if(!down&&(wg_drag>=0||wg_held)){
            bool dragged=wg_drag>=0;
            wg_drag=-1;wg_held=false;
            if(dragged){
                for(int j=0;j<wg_draft.count;j++){
                    if(x>=wg_object[j].x && x<wg_object[j].x+wg_object[j].w &&
                       y>=wg_object[j].y && y<wg_object[j].y+wg_object[j].h){
                        wg_swap(&wg_draft,i,j);wg_chosen=j;break;
                    }
                }
                draw();
            }
            return true;
        }
    }
    // Never open recents or another page halfway through a draft.
    return !down&&(ax>=14||ay>=14);
}
