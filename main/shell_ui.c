// UI is single-threaded. Labels and images below also run in the native preview.
#include "shell_ui.h"
#include "qg_packages.h"
#include "qg_native.h"
#include "qg_link.h"
#ifdef QG_HOST_SERVICES
#include "qg_services.h"
#endif
#include "qg_net.h"
#include "qg_audio.h"
#include "qg_media.h"
#include "qg_ble.h"
#include "assets/qg_assets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "qg_wireless.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#define EMBED(sym) extern const uint8_t sym##_start[] asm("_binary_" #sym "_bin_start")
#else
#define EXT_RAM_BSS_ATTR
#define EMBED(sym) extern const uint8_t sym##_start[]
#endif
EMBED(lake_land);
EMBED(lake_port);
EMBED(icons);
EMBED(scenes);

typedef enum { HOME, LIBRARY, RECENTS, SETTINGS, MANAGE, DETAIL, REPLACE,
               FOCUS, PLANNED, DEVICE, EXTRA, CONFIRM_APP, READ_CARD, NATIVE, ARRANGE, TIME_VIEW, SUN, BUTTONS } page_t;
typedef enum { NONE, GO_HOME, GO_BACK, ALL, TASKS, LAUNCH, EDIT, HIDE, UNPIN, PIN,
               SLOT, UNDO, RESUME, DISMISS, TURN, BRIGHT, SLEEP, MANAGER, STATUS,
               MINUTES, START_PAUSE, RESET_TIMER, GOTO_FOCUS, EXTRA_ACT, VOLUME, SEEK, STORE_TAB, STORE_REFRESH, STORE_QUICK,
               GRID_STEP, STORE_PAGE, STORE_CONFIRM, STORE_EXEC, CARD_STEP, NATIVE_KEY, CUSTOMIZE, TOGGLE_TILE, SAVE_TILES, NETWORK, SHOW_TIME, SUN_ACT, WIDGET_ACT, BUTTON_ACT, OPEN_BUTTONS } action_t;
typedef struct { int16_t x, y, w, h; action_t op; int arg; } target_t;
enum { BG=0x101A2D, PANEL=0x1C2940, SOFT=0x273956, WHITE=0xFAFCFF,
       DIM=0xB0BED6, TEAL=0x99BEFF, INK=0x102548, CORAL=0xFFA890, ACCENT=0x3268EB };
#define F14 (&qg_14)
#define F18 (&qg_18)
#define F24 (&qg_24)
#define CLOCK (&lv_font_montserrat_48)

static shell_model_t *s;
static ui_platform_t platform;
static system_info_t sys;
static lv_image_dsc_t icons[QG_ICON_COUNT], walls[2];
static lv_obj_t *root, *timer_value, *top_focus, *focus_ring, *clock_value, *date_value;
static lv_obj_t *brightness_bar, *brightness_value, *cards[3], *pressed_box;
static int W,H,card_x[3],card_y,card_gap,slider_x,slider_w;
static app_id_t selected, planned, draft[SHELL_HOME_SLOTS];
static int64_t now_ms, last_input, notice_end;
static int prev_sec, center, grid_page, grid_pages, grab_x, grab_y;
static page_t page, origin, edit_origin;
#include "widget_layout.h"
static int widget_page=1;
static bool widget_editing;
static uint32_t widgets_cache_key(void);
static void widgets_restore_live(void);
static const char *sd_page_name(void);
static const char *buttons_page_name(void);
static bool native_control_active(void);
static target_t targets[56], active;
static unsigned target_count;
static bool pressed, consumed, sleeping;
static int64_t since;
static const char *notice;
static void draw(void);
static bool land(void) { return s->prefs.landscape; }
static int clamp(int x,int a,int b) { return x<a?a:x>b?b:x; }
static lv_color_t col(int c) { return lv_color_hex(c); }
static const char *extra_name(void);
const char *ui_page(void) {
    if(page==BUTTONS)return buttons_page_name();
    if(page==SUN)return sd_page_name();
    if(page==EXTRA) return extra_name();
    if(page==SETTINGS) return "display";
    if(page==CONFIRM_APP)return "uninstall";
    if(page==NATIVE)return "native";
    if(page==ARRANGE)return "arrange";
    if(page==TIME_VIEW)return "clock";
    if(page==READ_CARD)return "card";
    static const char *names[]={"home","library","tasks","settings","manage","detail","replace","focus","preview","device"};
    return names[page];
}

static lv_obj_t *box(lv_obj_t *p,int x,int y,int w,int h,int radius,int color,int opacity)
{
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o,false);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_style_bg_color(o,col(color),0);
    lv_obj_set_style_bg_opa(o,opacity,0);
    return o;
}

static lv_obj_t *label(lv_obj_t *p,int x,int y,int width,const lv_font_t *font,int color,
                       lv_text_align_t align,const char *str)
{
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,col(color),0);
    lv_obj_set_style_text_align(o,align,0);
    lv_obj_set_width(o,width);
    lv_obj_set_pos(o,x,y);
    lv_label_set_text(o,str);
    return o;
}
static lv_obj_t *mid(lv_obj_t *p,int x,int y,int width,const lv_font_t *font,int color,const char *str)
{
    return label(p,x,y,width,font,color,LV_TEXT_ALIGN_CENTER,str);
}
static lv_obj_t *left(lv_obj_t *p,int x,int y,int width,const lv_font_t *font,int color,const char *str)
{
    return label(p,x,y,width,font,color,LV_TEXT_ALIGN_LEFT,str);
}
static void hit(int x,int y,int w,int h,action_t op,int arg)
{
    if(target_count<sizeof(targets)/sizeof(targets[0]))
        targets[target_count++]=(target_t){x,y,w,h,op,arg};
}
static lv_obj_t *button(int x,int y,int w,int h,const char *text,action_t op,int arg,bool primary)
{
    lv_obj_t *o=box(root,x,y,w,h,h/2,primary?ACCENT:SOFT,255);
    const lv_font_t *font=(h>=44&&w>=88)?F18:F14;
    mid(o,0,(h-font->line_height)/2,w,font,WHITE,text);
    int dy=h<44?(44-h)/2:0;
    hit(x,y-dy,w,h+2*dy,op,arg);
    return o;
}

static lv_obj_t *image(lv_obj_t *p,int x,int y,const lv_image_dsc_t *src)
{
    lv_obj_t *o=lv_image_create(p);
    lv_image_set_src(o,src);
    lv_obj_set_pos(o,x,y);
    return o;
}
static void icon(lv_obj_t *p,int x,int y,app_id_t id)
{
    if(id>0 && id<=APP_PHOTOS) image(p,x,y,&icons[id-1]);
    else if(id==APP_MAC_CONTROL && (shell_installed(s,id)?qg_installed.item[id].route:qg_available.item[id].route)==QG_NATIVE_ROUTE){
        lv_obj_t *b=box(p,x,y,50,50,14,0x416AE4,255);
        for(int i=0;i<4;i++)box(b,10+16*(i%2),10+16*(i/2),14,14,5,i==0?0x7FF0DB:WHITE,255);
    }
    else if((id==13||id==14) && (shell_installed(s,id)?qg_installed.item[id].route:qg_available.item[id].route)==QG_NATIVE_ROUTE){
        lv_obj_t *b=box(p,x,y,50,50,14,id==13?0x88CFFF:0x66F3CF,255);
        if(id==13){
            box(b,8,10,34,24,5,0x10294D,255);box(b,11,13,28,18,3,0x88CFFF,255);
            box(b,22,33,6,6,1,0x10294D,255);box(b,15,38,20,3,2,0x10294D,255);
        }else mid(b,1,9,48,F24,0x132A36,">_");
    }
    else if((id==11 || id==12) &&
            (shell_installed(s,id)?qg_installed.item[id].route:qg_available.item[id].route)==QG_NATIVE_ROUTE)
        image(p,x,y,&icons[id==11?8:9]);
    else if(id>=10 && id<=SHELL_MAX_APPS && (shell_installed(s,id)?qg_installed.item[id].route:qg_available.item[id].route)==QG_NATIVE_ROUTE){
        lv_obj_t *b=box(p,x,y,50,50,14,0x19424B,255);
        box(b,9,9,32,9,4,0xD6FFF6,255);
        for(int i=0;i<6;i++)box(b,9+i%3*12,22+i/3*11,8,8,3,i%3==2?0xFFBE79:TEAL,255);
    }else if(id>=QG_FIRST_CARD){
        int color=id%3==0?0x158781:id%3==1?0x516FD4:0x815ABA;
        lv_obj_t *b=box(p,x,y,50,50,14,color,255);
        box(b,12,9,26,32,5,WHITE,255);
        box(b,17,16,16,3,1,color,255);
        box(b,17,23,13,3,1,color,255);
        box(b,17,30,9,3,1,color,255);
        box(b,30,28,5,14,1,0xFFD58C,255);
    }else {
        lv_obj_t *b=box(p,x,y,50,50,14,SOFT,235);
        mid(b,0,10,50,F24,TEAL,"+");
    }
}
static void time_text(char *dst,size_t size,int seconds)
{
    snprintf(dst,size,"%02d:%02d",seconds/60,seconds%60);
}
static void refresh_clock(void)
{
    char str[72];
    if(clock_value){
        if(sys.rtc_valid) snprintf(str,sizeof str,"%02d:%02d",sys.local.tm_hour,sys.local.tm_min);
        else strcpy(str,"--:--");
        lv_label_set_text(clock_value,str);
    }
    if(date_value){
        static const char *wd[]={"日","一","二","三","四","五","六"};
        if(sys.rtc_valid) snprintf(str,sizeof str,"%d月%d日   星期%s",sys.local.tm_mon+1,sys.local.tm_mday,wd[clamp(sys.local.tm_wday,0,6)]);
        else strcpy(str,"时间待同步");
        lv_label_set_text(date_value,str);
    }
}
static void refresh_timer(void)
{
    int sec=shell_focus_seconds(s,now_ms);
    if(sec==prev_sec) return;
    prev_sec=sec;
    char str[32];
    time_text(str,sizeof str,sec);
    if(timer_value) lv_label_set_text(timer_value,str);
    if(top_focus) lv_label_set_text(top_focus,str);
    if(focus_ring) lv_arc_set_value(focus_ring,sec);
}
static void badge(lv_obj_t *p,int x,int y,int color,const char *symbol)
{
    lv_obj_t *o=box(p,x,y,30,30,9,color,255);
    mid(o,0,(30-lv_font_montserrat_14.line_height)/2,30,&lv_font_montserrat_14,WHITE,symbol);
}
static const lv_image_dsc_t nav_tiles[]={
    {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w=20,.h=20,.stride=80},
     .data_size=1600,.data=icons_start+QG_ICON_COUNT*QG_ICON_BYTES},
    {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w=20,.h=20,.stride=80},
     .data_size=1600,.data=icons_start+QG_ICON_COUNT*QG_ICON_BYTES+1600}
};
static void outline(lv_obj_t *p,int x,int y,int w,int h,int r,int c,int border)
{
    lv_obj_t *o=box(p,x,y,w,h,r,BG,0);
    lv_obj_set_style_border_color(o,col(c),0);
    lv_obj_set_style_border_width(o,border,0);
}
static void navigation_bar(void)
{
    const int y=H-21;
    image(root,25,y-10,&nav_tiles[0]);
    hit(5,H-43,60,43,page==LIBRARY?GO_HOME:ALL,0);
    box(root,(W-92)/2,y-2,92,4,2,WHITE,245);
    hit(W/2-73,H-42,146,42,GO_HOME,0);
    image(root,W-46,y-10,&nav_tiles[1]);
    hit(W-68,H-43,63,43,page==RECENTS?GO_HOME:TASKS,0);
}
static void indicators(int y);
static void chrome(const char *title)
{
    navigation_bar();
    if(title){
        mid(root,6,7,40,F24,WHITE,"‹");
        hit(0,1,49,47,GO_BACK,0);
        left(root,51,13,land()?205:127,F18,WHITE,title);
    }
    if(page==LIBRARY || page==ARRANGE)return;
    if(page==RECENTS){
        char count[20];
        if(s->recent_count){
            center=clamp(center,0,s->recent_count-1);
            snprintf(count,sizeof count,"%d / %d",center+1,s->recent_count);
            label(root,W-104,15,85,F14,WHITE,LV_TEXT_ALIGN_RIGHT,count);
        }
        return;
    }
    const bool timing=(s->focus_state==FOCUS_RUNNING || s->focus_state==FOCUS_PAUSED) && page!=FOCUS;
    if(timing){
        int x=page==HOME?(land()?W/2-34:15):W-(land()?197:84);
        int y=page==HOME?7:10;
        box(root,x,y,68,28,14,INK,255);
        top_focus=mid(root,x,y+4,68,F14,TEAL,"");
        hit(x-5,y-6,78,40,GOTO_FOCUS,0);
    }
    if(!timing || land() || page==HOME)indicators(page==HOME?11:15);
}

static const char *app_title(app_id_t id)
{
    if(!id || id>SHELL_MAX_APPS || id==APP_SETTINGS)return shell_name(id);
    const qg_package_t *pkg=shell_installed(s,id)?&qg_installed.item[id]:&qg_available.item[id];
    return pkg->name[0]?pkg->name:shell_name(id);
}
static void tile(lv_obj_t *p,app_id_t id,int x,int y,int width)
{
    int cx=x+width/2;
    icon(p,cx-25,y,id);
    if(!id) return;
    bool hidden=shell_hidden(s,id);
    lv_obj_t *name=mid(p,x,y+54,width,F14,hidden?DIM:WHITE,app_title(id));
    lv_label_set_long_mode(name,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name,20);
    if(hidden || shell_new(s,id))
        box(p,cx+17,y,10,10,5,hidden?CORAL:TEAL,255);
}

static void market_open(void);
static void native_forget(app_id_t id);
#include "apps_ui.inc"
static const char *extra_name(void){
    static const char *names[]={"settings","wifi","portal","bluetooth","peer","sound","storage","walls","crop",
        "xiaozhi","agenda","music","weather","camera","album","photo","forget-network","forget-peer","delete","remote"};
    return names[view];
}
static void indicators(int y)
{
    char text[14];
    if(sys.battery>=0)snprintf(text,sizeof text,"%d%%",sys.battery);
    else strcpy(text,"--");
    label(root,W-91,y-1,47,F14,WHITE,LV_TEXT_ALIGN_RIGHT,text);
    outline(root,W-38,y+3,21,12,3,WHITE,1);
    box(root,W-16,y+7,2,4,1,WHITE,255);
    if(sys.battery>0)box(root,W-36,y+5,clamp((sys.battery*17+50)/100,1,17),8,1,
                        sys.charging?0x72F9C1:sys.battery<15?CORAL:WHITE,255);
    if(net.portal || net.connecting)
        label(root,W-147,y-1,57,F14,WHITE,LV_TEXT_ALIGN_RIGHT,net.portal?"热点":"连接中");
    else if(net.connected)mid(root,W-108,y,22,&lv_font_montserrat_14,WHITE,LV_SYMBOL_WIFI);
    if(page==HOME)hit(W-146,0,142,38,NETWORK,0);
}
static void home(void)
{
    const int cols=land()?6:3, width=(W-20)/cols;
    int base=land()?198:263;
    clock_value=label(root,land()?19:0,land()?16:38,land()?218:W,CLOCK,WHITE,
                      land()?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_CENTER,"");
    date_value=label(root,land()?23:0,land()?77:101,land()?218:W,F14,WHITE,
                     land()?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_CENTER,"");
    hit(land()?10:46,land()?9:36,land()?192:228,60,SHOW_TIME,0);
    if(shell_installed(s,APP_SCHEDULE)&&!shell_hidden(s,APP_SCHEDULE))
        hit(land()?10:46,land()?69:96,land()?192:228,land()?37:29,LAUNCH,APP_SCHEDULE);
    const qg_weather_t *w=&net.weather;
    if(shell_installed(s,APP_WEATHER)&&!shell_hidden(s,APP_WEATHER)){
        int y=land()?40:130;
        if(w->valid){
            char temp[16],desc[48];
            snprintf(temp,sizeof temp,"%d°",w->current);
            snprintf(desc,sizeof desc,"%s%s",w->condition,(!net.connected||w->cached)?" · 缓存":"");
            const lv_font_t *f=land()?&lv_font_montserrat_32:F18;
            int tw=wx_width(temp,f);
            int x=land()?W-19-tw-39:(W-48-tw-clamp(wx_width(desc,F14),0,145))/2;
            wx_sprite(x,y+1,wx_condition(w->condition,sys.rtc_valid?sys.local.tm_hour:-1));
            left(root,x+38,y+(land()?-3:4),tw+4,f,WHITE,temp);
            lv_obj_t *d=label(root,land()?W-196:x+tw+48,y+(land()?33:5),land()?177:147,F14,WHITE,
                              land()?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT,desc);
            lv_obj_set_height(d,22);
            lv_label_set_long_mode(d,LV_LABEL_LONG_MODE_DOTS);
        }else{
            mid(root,land()?W-113:W/2-55,y+6,110,F14,WHITE,net.connected?"查看天气  ›":"天气离线");
        }
        hit(land()?W-169:31,land()?38:123,land()?163:258,land()?67:45,LAUNCH,APP_WEATHER);
    }
    for(int i=0;i<SHELL_HOME_SLOTS;i++){
        int x=10+(i%cols)*width, y=base+i/cols*90;
        app_id_t id=s->prefs.home[i];
        tile(root,id,x,y,width);
        hit(x,y-5,width,80,id?LAUNCH:ALL,id);
    }
}

static void clock_face(lv_obj_t *parent,int x,int y,int d,int hour,int minute)
{
    static lv_point_precise_t hands[2][2];
    lv_obj_t *dial=box(parent,x,y,d,d,d/2,0xEDF3FF,255);
    const int cx=d/2,r=cx-(d>50?12:5),tick=d>50?5:2;
    for(int i=0;i<12;i++){
        int u=cx+r*lv_trigo_sin(i*30)/32768, v=cx-r*lv_trigo_cos(i*30)/32768;
        box(dial,u-tick/2,v-tick/2,tick,tick,tick/2,0x456187,255);
    }
    if(hour<0)return;
    for(int j=0;j<2;j++){
        int angle=j?minute*6:hour%12*30+minute/2,len=r*(j?82:57)/100;
        hands[j][0]=(lv_point_precise_t){cx,cx};
        hands[j][1]=(lv_point_precise_t){cx+len*lv_trigo_sin(angle)/32768,cx-len*lv_trigo_cos(angle)/32768};
        lv_obj_t *line=lv_line_create(dial);
        lv_line_set_points(line,hands[j],2);
        lv_obj_set_style_line_rounded(line,true,0);
        lv_obj_set_style_line_width(line,d>50?6:2,0);
        lv_obj_set_style_line_color(line,col(0x182842),0);
    }
    box(dial,cx-tick, cx-tick,2*tick,2*tick,tick,0xFF723F,255);
}
static void clock_screen(void)
{
    clock_face(root,land()?34:69,land()?72:77,182,sys.rtc_valid?sys.local.tm_hour:-1,sys.local.tm_min);
    int x=land()?224:0, w=land()?238:W,y=land()?118:289;
    clock_value=mid(root,x,y,w,CLOCK,WHITE,"");
    date_value=mid(root,x,y+65,w,F18,DIM,"");
}

static void app_grid(bool replace)
{
    app_id_t ids[SHELL_MAX_APPS];
    int n=shell_list(s,ids,false);
    if(replace){n=5;memcpy(ids,s->prefs.home,n);}
    bool editing=page==ARRANGE;
    if(editing)button(W-91,9,76,34,"完成",SAVE_TILES,0,true);
    else if(!replace){
        button(W-181,9,77,34,"应用库",MANAGER,0,false);
        button(W-96,9,83,34,"编辑桌面",CUSTOMIZE,0,false);
    }
    // Only construct the visible page. Card packages never own an LVGL tree.
    int cols=land()?(replace?5:6):3, width=(W-20)/cols, capacity=12;
    int total=n+(replace||editing?0:2);
    grid_pages=(total+capacity-1)/capacity;
    if(!replace)grid_page=clamp(grid_page,0,grid_pages?grid_pages-1:0);
    int first=replace?0:grid_page*capacity;
    int start=grid_pages>1?57:land()?70:60,dy=grid_pages>1?82:land()?99:93;
    for(int i=0;i<capacity && first+i<total;i++){
        int x=10+i%cols*width, y=start+i/cols*dy;
        if(first+i>=n){
            bool clock=first+i>n;
            image(root,x+width/2-25,y,&icons[clock?11:10]);
            mid(root,x,y+54,width,F14,WHITE,clock?"时钟":"应用库");
            hit(x,y-3,width,dy-3,clock?SHOW_TIME:MANAGER,0);
            continue;
        }
        app_id_t id=ids[first+i];
        tile(root,id,x,y,width);
        if(editing){
            int slot=0;
            while(slot<SHELL_HOME_SLOTS && draft[slot]!=id)slot++;
            char flag[4]="+";
            if(slot<SHELL_HOME_SLOTS)flag[0]='1'+slot;
            lv_obj_t *tag=box(root,x+width/2+9,y-4,22,22,11,slot<SHELL_HOME_SLOTS?ACCENT:SOFT,255);
            mid(tag,0,1,22,F14,WHITE,flag);
        }
        hit(x,y-3,width,dy-3,replace?SLOT:editing?TOGGLE_TILE:LAUNCH,replace?i:id);
    }
    if(grid_pages>1){
        char count[32];snprintf(count,sizeof count,"%d / %d",grid_page+1,grid_pages);
        int y=H-82;
        button(W/2-107,y,56,34,"‹",GRID_STEP,-1,false);
        button(W/2+51,y,56,34,"›",GRID_STEP,1,false);
        mid(root,W/2-48,y+8,96,F14,WHITE,count);
    }
    if(replace) mid(root,8,land()?192:310,W-16,F14,DIM,"轻点首页位置，原应用仍可在全部应用中打开");
}

static void adjust_bar(void)
{
    char str[12];
    snprintf(str,sizeof str,"%u%%",s->prefs.brightness);
    lv_label_set_text(brightness_value,str);
    lv_obj_set_width(brightness_bar,12+(slider_w-12)*(s->prefs.brightness-20)/80);
}

static const uint16_t sleeps[]={30,120,300,0};
static void settings(void)
{
    int x=land()?20:16, w=W-2*x, y=land()?61:78, row=land()?56:73;
    box(root,x,y,w,row*3,20,PANEL,255);
    for(int i=1;i<=2;i++) box(root,x+16,y+row*i,w-32,1,0,SOFT,255);
    int text_x=x+16;
    left(root,text_x,y+row/2-11,76,F18,WHITE,"亮度");
    slider_x=text_x+(land()?90:52);
    slider_w=x+w-slider_x-73;
    box(root,slider_x,y+row/2-5,slider_w,10,5,SOFT,255);
    brightness_bar=box(root,slider_x,y+row/2-5,slider_w,10,5,TEAL,255);
    brightness_value=mid(root,x+w-66,y+row/2-9,60,F14,TEAL,"");
    adjust_bar();
    hit(slider_x-8,y,slider_w+16,row,BRIGHT,0);
    left(root,text_x,y+row+row/2-11,106,F18,WHITE,"屏幕方向");
    int right=x+w-12, btn=land()?82:59;
    button(right-2*btn-6,y+row+row/2-17,btn,34,"横屏",TURN,1,land());
    button(right-btn,y+row+row/2-17,btn,34,"竖屏",TURN,0,!land());
    int line=y+row*2+row/2;
    left(root,text_x,line-11,128,F18,WHITE,"自动熄屏");
    const char *sleep=s->prefs.sleep_s==30?"30 秒":s->prefs.sleep_s==120?"2 分钟":s->prefs.sleep_s==300?"5 分钟":"从不";
    char sleep_text[40];snprintf(sleep_text,sizeof sleep_text,"%s   ›",sleep);
    label(root,right-130,line-10,122,F18,TEAL,LV_TEXT_ALIGN_RIGHT,sleep_text);
    hit(x,y+row*2,w,row,SLEEP,0);
    y+=row*3+(land()?10:22);
    button(x,y,w/2-5,land()?41:52,"应用库",MANAGER,0,false);
    button(x+w/2+5,y,w/2-5,land()?41:52,"设备状态",STATUS,0,false);
    if(!land()) mid(root,10,390,W-20,F14,DIM,"轻点自动熄屏可更改时长");
}

static void device(void)
{
    int x=15,y=land()?55:69,step=land()?31:49,w=W-2*x;
    box(root,x,y,w,7*step,18,PANEL,255);
    char str[72];
    if(sys.sd_ok) snprintf(str,sizeof str,"%u.%02u GiB 可用",(unsigned)(sys.sd_free>>30),
                            (unsigned)(((sys.sd_free&0x3fffffffU)*100)>>30));
    else strcpy(str,sys.sd_checked?"未挂载":"检测中");
    char hw[64];
    snprintf(hw,sizeof hw,"Flash %uM · PSRAM %uM",sys.flash_mb,sys.ram_mb);
    const char *keys[]={"设备","栖光 OS","内存","TF 卡","时钟","网络","声音 / 配置"};
    const char *values[]={"ESP32-C5 · 3.5-C",sys.version,hw,str,sys.rtc_valid?"RTC 正常":"时间待同步",
        net.connected?"Wi-Fi 在线":"离线",sys.fault?"存储异常":audio.audio_ready?"正常":"音频未就绪"};
    for(int i=0;i<7;i++){
        left(root,x+15,y+step*i+step/2-10,90,F14,DIM,keys[i]);
        label(root,x+85,y+step*i+step/2-10,w-100,F14,WHITE,LV_TEXT_ALIGN_RIGHT,values[i]);
    }
}

#include "render_cache.inc"
#include "store_ui.inc"
#include "native_ui.inc"

static void focus(void)
{
    const int d=land()?180:194, x=land()?33:(W-d)/2, y=land()?75:68;
    focus_ring=lv_arc_create(root);
    lv_obj_remove_style_all(focus_ring);
    lv_obj_set_size(focus_ring,d,d);
    lv_obj_set_pos(focus_ring,x,y);
    lv_arc_set_rotation(focus_ring,270);
    lv_arc_set_bg_angles(focus_ring,0,360);
    lv_arc_set_range(focus_ring,0,s->focus_minutes*60);
    lv_obj_set_style_arc_width(focus_ring,8,LV_PART_MAIN);
    lv_obj_set_style_arc_width(focus_ring,8,LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(focus_ring,true,LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(focus_ring,col(SOFT),LV_PART_MAIN);
    lv_obj_set_style_arc_color(focus_ring,col(0xFF814C),LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(focus_ring,255,LV_PART_MAIN);
    lv_obj_set_style_arc_opa(focus_ring,255,LV_PART_INDICATOR);
    timer_value=mid(root,x,y+d/2-28,d,&lv_font_montserrat_32,WHITE,"");
    const char *phase[]={"准备开始","专注中","已暂停","本轮完成"};
    mid(root,x,y+d/2+15,d,F14,DIM,phase[s->focus_state]);
    int bx=land()?252:49, by=land()?99:287, bw=land()?190:222, seg=(bw-18)/3;
    const int minutes[]={15,25,45};
    const char *choices[]={"15 分","25 分","45 分"};
    for(int i=0;i<3;i++){
        lv_obj_t *b=button(bx+(seg+9)*i,by,seg,42,choices[i],MINUTES,minutes[i],false);
        lv_obj_set_style_radius(b,13,0);
        lv_obj_set_style_bg_color(b,col(s->focus_minutes==minutes[i]?0xF46B36:PANEL),0);
    }
    const char *action[]={"开始","暂停","继续","再来一轮"};
    lv_obj_t *start=button(bx,by+60,bw-62,46,action[s->focus_state],START_PAUSE,0,true);
    lv_obj_set_style_bg_color(start,col(0xF46B36),0);
    button(bx+bw-52,by+60,52,46,"重置",RESET_TIMER,0,false);
}

static void preview(void)
{
    const char *text=planned==APP_AI?"后续将接入小智官方语音服务":"此应用将在后续版本开放";
    int y=land()?72:122;
    icon(root,(W-50)/2,y,planned);
    mid(root,12,y+68,W-24,F24,WHITE,shell_name(planned));
    mid(root,12,y+110,W-24,F14,DIM,text);
    button(W/2-66,y+151,132,42,"回到桌面",GO_HOME,0,false);
}

static void task_cards(void)
{
    if(!s->recent_count) {
        mid(root,0,H/2-30,W,F24,WHITE,"暂无任务");
        mid(root,0,H/2+12,W,F14,DIM,"打开的应用会出现在这里");
        return;
    }
    const int w=land()?244:210,h=task_height();
    card_y=land()?74:99;
    card_gap=w+16;
    center=clamp(center,0,s->recent_count-1);
    for(int i=0;i<3;i++){
        int idx=task_index(i);
        if(idx<0 || idx>=s->recent_count)continue;
        int x=(W-w)/2+(i-1)*card_gap;
        card_x[i]=x;
        app_id_t app=s->recent[idx];
        int bg=app==APP_AI?0x302F68:app==APP_WEATHER?0x275D99:
               app==APP_MUSIC?0x443457:app==APP_FOCUS?0x312636:PANEL;
        lv_obj_t *card=cards[i]=box(root,x,card_y,w,h,CARD_RADIUS,bg,255);
        hit(x,card_y,w,h,RESUME,idx);
        lv_obj_t *title=left(card,16,12,w-65,F18,WHITE,app_title(app));
        lv_label_set_long_mode(title,LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(title,25);
        if(i==1){
            mid(card,w-48,7,42,F24,WHITE,"×");
            hit(x+w-51,card_y,51,46,DISMISS,idx);
        }
        int cy=(h+35)/2;
        if(app==APP_FOCUS){
            char t[20];time_text(t,sizeof t,shell_focus_seconds(s,now_ms));
            lv_obj_t *clock=mid(card,0,cy-31,w,&lv_font_montserrat_32,WHITE,t);
            if(i==1)timer_value=clock;
            const char *summary[]={"准备开始","专注中","已暂停","已完成"};
            mid(card,0,cy+14,w,F14,CORAL,summary[s->focus_state]);
        }else if(app==APP_SETTINGS){
            char detail[32];
            snprintf(detail,sizeof detail,"亮度  %u%%",s->prefs.brightness);
            int r=land()?46:58;
            for(int j=0;j<2;j++){
                int y=cy-r-3+j*(r+6);
                lv_obj_t *row=box(card,14,y,w-28,r,12,SOFT,255);
                badge(row,8,(r-30)/2,j?0x3377DB:0xE78732,j?LV_SYMBOL_REFRESH:LV_SYMBOL_EYE_OPEN);
                left(row,50,(r-20)/2,w-83,F14,WHITE,j?(land()?"横屏":"竖屏"):detail);
            }
        }else{
            icon(card,(w-50)/2,cy-41,app);
            mid(card,8,cy+17,w-16,F14,WHITE,card_status(app));
        }
    }
    int dots=s->recent_count<=12?s->recent_count:1;
    for(int j=0;j<dots;j++)
        box(root,(W-10*dots)/2+j*10,card_y+h+(land()?15:40),6,6,3,
            (j==center || dots==1)?WHITE:0x7487AA,255);
}
#include "sundial.inc"
#include "widgets_ui.inc"
#include "console_ui.inc"
#include "sundial_events.inc"
#include "control_app.inc"
#include "buttons_ui.inc"
static const char *sd_page_name(void)
{
    static const char *names[]={"standby","idle-settings","deck","notices","clipboard","connection","confirmation","notice","keys"};
    return names[sd_view];
}
static void draw(void)
{
    static const char *titles[]={NULL,"全部应用","最近任务","设置","应用库","应用详情",
                                 "首页位置","专注",NULL,"设备状态"};
    frame_obj=song_pos=vol_fill=vol_text=subtitle_label=NULL;
    W=land()?480:320; H=land()?320:480;
    if(lv_color_to_u32(lv_obj_get_style_bg_color(root,0))!=lv_color_to_u32(col(page==RECENTS?TASK_BG:BG)))
        lv_obj_set_style_bg_color(root,col(page==RECENTS?TASK_BG:BG),0);
    lv_obj_clean(root);
    target_count=0; prev_sec=-1;
    timer_value=top_focus=focus_ring=clock_value=date_value=pressed_box=NULL;
    brightness_bar=brightness_value=NULL;
    memset(cards,0,sizeof cards);
    faces_pending=moving_ready=false;last_dx=0;
    if(page!=RECENTS && page!=HOME && page!=LIBRARY)free_faces();
    if(desktop_restore())return;
    if(page==HOME)image(root,0,0,desktop_wall());
    if(page!=BUTTONS && page!=SUN && !(page==HOME&&widget_page) && !(page==EXTRA && (view==WEATHER || view==ASSISTANT)) && page!=MANAGE && page!=NATIVE)
        chrome(page==TIME_VIEW?"时钟":page==ARRANGE?"编辑桌面":page==CONFIRM_APP?"卸载应用":page==READ_CARD?app_title(planned):page==EXTRA?titles_x[view]:page==SETTINGS?"显示":page==PLANNED?"应用预览":titles[page]);
    switch(page){
        case HOME: if(widget_page)widgets_draw();else home();break;
        case BUTTONS: buttons_draw();break;
        case SUN: sd_draw();break;
        case TIME_VIEW: clock_screen();break;
        case LIBRARY: case ARRANGE: app_grid(false);break;
        case RECENTS: task_cards();break;
        case SETTINGS: settings();break;
        case MANAGE: market();break;
        case CONFIRM_APP:confirm_remove();break;
        case READ_CARD:read_card();break;
        case NATIVE:
            memset(widgets,0,sizeof widgets);
            navigation_bar();native_targets=target_count;
            native_render(0);
            break;
        case REPLACE: app_grid(true);break;
        case DETAIL: detail();break;
        case FOCUS: focus();break;
        case PLANNED: preview();break;
        case DEVICE: device();break;
        case EXTRA:render_extra();break;
    }
    if(notice && now_ms<notice_end) {
        int y=page==HOME?(land()?137:185):H-82;
        int width=264,x=page==HOME&&land()?42:(W-width)/2;
        lv_obj_t *pill=box(root,x,y,width,42,21,0x263E53,255);
        bool undo=s->can_undo && strcmp(notice,"已更新布局")==0;
        mid(pill,0,11,undo?173:width,F14,WHITE,notice);
        if(undo) mid(pill,width-99,11,99,F14,TEAL,"撤销");
        hit(x,y,width,42,undo?UNDO:NONE,0);
    }
    refresh_clock();refresh_timer();
    if(page==RECENTS)faces_pending=true;
    desktop_commit();
}
static void go(page_t dest)
{
    if(page==HOME && dest!=HOME)widgets_leave();
    if(page==SUN && dest!=SUN){
        sd_photo_release();sd_auto_idle=false;
        platform.backlight(sleeping?0:s->prefs.brightness);
        origin=HOME;
    }
    if(page==NATIVE && dest!=NATIVE){
#ifdef QG_HOST_SERVICES
        qg_services_close();
#endif
        qg_native_unload();
        memset(widgets,0,sizeof widgets);
    }
    leave_extra();
    page=dest;
    notice=NULL;
    if(dest==HOME)grid_page=0;
    draw();
}
static void message(const char *text)
{
    notice=text;
    notice_end=now_ms+2600;
    draw();
}
static void open_app(app_id_t id)
{
    if(!id || id>SHELL_MAX_APPS)return;
    if(page==NATIVE){
        if(planned==id)return;
        go(HOME); // Release the running module before loading a shortcut target.
    }
    if(!shell_installed(s,id)){
        if(!(qg_available.mask&QG_APP_BIT(id))){message("应用未安装，请检查 TF 卡");return;}
        market_parent=HOME;catalog_tab=true;market_offset=0;
        edit_origin=MANAGE;selected=id;go(DETAIL);return;
    }
    if(qg_installed.item[id].route==QG_NATIVE_ROUTE){
        launch_native(id);return;
    }
    if(!shell_open(s,id)){
        if(shell_hidden(s,id)){market_parent=HOME;catalog_tab=false;edit_origin=MANAGE;selected=id;go(DETAIL);}
        return;
    }
    if(page==HOME||page==LIBRARY||page==MANAGE)origin=page;
    if(id==APP_SETTINGS && origin==MANAGE)origin=HOME;
    app_id_t route=id==APP_SETTINGS?id:qg_installed.item[id].route;
    if(route==QG_CARD_ROUTE){planned=id;card_index=0;go(READ_CARD);return;}
    if(!shell_ready(route)){planned=id;go(PLANNED);return;}
    extra_app(route);
}
static void manage_app(app_id_t id)
{
    edit_origin=page;
    selected=id;
    go(DETAIL);
}
static void changed(void)
{
    page=edit_origin;
    message("已更新布局");
}
static void slider(int x)
{
    uint8_t level=20+clamp(x-slider_x,0,slider_w)*80/slider_w;
    if(s->prefs.brightness==level) return;
    s->prefs.brightness=level;
    platform.backlight(level);
    adjust_bar();
}
static void dispatch(action_t op,int arg)
{
    if(market_busy || pending_native)return;
    switch(op){
        case OPEN_BUTTONS:buttons_open();break;
        case BUTTON_ACT:buttons_action(arg);break;
        case WIDGET_ACT: widgets_action(arg);break;
        case SUN_ACT:sd_action(arg);break;
        case GO_HOME: go(HOME); break;
        case GO_BACK:
            switch(page){
                case BUTTONS:buttons_back();break;
                case SUN:sd_back();break;
                case EXTRA:back_extra();break;
                case SETTINGS:case DEVICE:enter(HUB);break;
                case MANAGE:if(market_parent==EXTRA)enter(HUB);else go(market_parent);break;
                case CONFIRM_APP:go(quick_confirm?MANAGE:DETAIL);break;
                case DETAIL:go(edit_origin);break;
                case REPLACE:go(DETAIL);break;
                case ARRANGE:go(LIBRARY);break;
                case LIBRARY: case RECENTS:go(HOME);break;
                default:go(origin);break;
            }
            break;
        case ALL:grid_page=0;go(LIBRARY);break;
        case NETWORK:open_app(APP_SETTINGS);enter(WIFI);break;
        case SHOW_TIME: origin=page;go(TIME_VIEW);break;
        case CUSTOMIZE:
            memcpy(draft,s->prefs.home,sizeof draft);
            go(ARRANGE);break;
        case TOGGLE_TILE:{
            if(arg==APP_SETTINGS){message("设置固定在最后一格");break;}
            int found=-1,empty=-1;
            for(int i=0;i<SHELL_HOME_SLOTS-1;i++){
                if(draft[i]==arg)found=i;
                if(!draft[i] && empty<0)empty=i;
            }
            if(found>=0)draft[found]=0;
            else if(empty>=0)draft[empty]=arg;
            else {message("请先移除一个常用应用");break;}
            notice=NULL;draw();break;
        }
        case SAVE_TILES:{
            bool modified=shell_set_home(s,draft);
            go(HOME);if(modified)message("已更新布局");break;
        }
        case TASKS:center=0;go(RECENTS);break;
        case LAUNCH:open_app(arg);break;
        case NATIVE_KEY:if(page==NATIVE)native_render(arg);break;
        case GOTO_FOCUS:open_app(APP_FOCUS);break;
        case EDIT:manage_app(arg);break;
        case HIDE:if(shell_hide(s,selected,arg)) changed();break;
        case UNPIN:if(shell_unpin(s,selected)) changed();break;
        case PIN:
            if(shell_pin(s,selected,-1)) changed();
            else go(REPLACE);
            break;
        case SLOT:if(shell_pin(s,selected,arg)) changed();else go(DETAIL); break;
        case UNDO:if(shell_undo(s)) message("已撤销");break;
        case RESUME:
            if(arg==center) open_app(s->recent[center]);
            else {center=arg;draw();}
            break;
        case DISMISS:
            if(arg>=0 && arg<s->recent_count){end_task(s->recent[arg]);shell_close(s,s->recent[arg]);}
            draw();break;
        case TURN:
            if(land()==(bool)arg) break;
            if(platform.rotate(arg)){ s->prefs.landscape=arg;draw(); }
            else message("切换失败");
            break;
        case SLEEP:
            for(int i=0;i<4;i++) if(sleeps[i]==s->prefs.sleep_s){s->prefs.sleep_s=sleeps[(i+1)%4];break;}
            draw();break;
        case MANAGER:market_open();break;
        case STORE_TAB:catalog_tab=arg;market_offset=0;draw();break;
        case STORE_REFRESH:
            if(!sys.sd_ok)message("请先挂载 TF 卡");
            else if(qg_market_request(0,false)){market_busy=true;draw();}
            else message("存储忙，请稍后重试");
            break;
        case STORE_QUICK:store_quick(arg);break;
        case GRID_STEP:grid_page+=arg;draw();break;
        case STORE_PAGE:market_offset+=arg;draw();break;
        case STORE_CONFIRM:
            quick_confirm=page==MANAGE;
            if(quick_confirm){
                if(arg<=0 || arg>SHELL_MAX_APPS || arg==APP_SETTINGS || !shell_installed(s,arg))break;
                selected=arg;edit_origin=MANAGE;
            }
            go(CONFIRM_APP);break;
        case STORE_EXEC:begin_deploy(arg!=0);break;
        case CARD_STEP:card_index+=arg;draw();break;
        case STATUS:go(DEVICE);break;
        case MINUTES:
            if(shell_focus_select(s,arg)) draw();
            else message("请先重置当前计时");
            break;
        case START_PAUSE:
            if(s->focus_state==FOCUS_RUNNING) shell_focus_pause(s,now_ms);
            else shell_focus_start(s,now_ms);
            draw();break;
        case RESET_TIMER:shell_focus_reset(s);draw();break;
        case EXTRA_ACT:extra_action(arg);break;
        case SEEK:case VOLUME:case BRIGHT: case NONE:break;
    }
}

static void press_clear(void)
{
    if(pressed_box){lv_obj_delete(pressed_box);pressed_box=NULL;}
}
static void handle_hold(void)
{
    if(page==HOME&&widget_page)widgets_hold();
    if(!consumed && pressed && active.op==LAUNCH && now_ms-since>=500) {
        consumed=true;
        manage_app(active.arg);
    }
}
#include "button_actions.inc"
void ui_pointer(bool down,int x,int y,int64_t now)
{
    now_ms=now;
    if(market_busy || pending_native)return;
    if(!pressed && !down) return;
    last_input=now;
    if(down&&!pressed){
        pressed=true; since=now; grab_x=x; grab_y=y;
        consumed=false; active=(target_t){0};
        if(sleeping){
            consumed=true;
            wake_screen();
            return;
        }
        for(unsigned j=target_count;j>0;j--){
            target_t t=targets[j-1];
            if(x>=t.x && x<t.x+t.w && y>=t.y && y<t.y+t.h){ active=t;break; }
        }
        if(sd_range())sd_slide(x,false);
        else if(active.op==VOLUME || active.op==SEEK) media_slider(active.op,x,false);
        else if(active.op==BRIGHT) slider(x);
        else if(active.op!=NONE && active.op!=RESUME)
            pressed_box=box(root,active.x,active.y,active.w,active.h,16,WHITE,34);
        return;
    }
    int dx=x-grab_x,dy=y-grab_y;
    int ax=abs(dx),ay=abs(dy);
    if(!down) {pressed=false;press_clear();}
    if(consumed) return;
    if(sd_range()){sd_slide(x,!down);return;}
    if(page==HOME&&widget_page&&widgets_pointer(down,x,y))return;
    if(active.op==VOLUME||active.op==SEEK){media_slider(active.op,x,!down);return;}
    if(active.op==BRIGHT){slider(x);return;}
    if(ax>9||ay>9) {
        press_clear();
        if(active.op==LAUNCH) active.op=NONE;
    }
    if(subtitle_label && subtitle_max && grab_y>110 && grab_y<H-93 && ay>ax && (down||ay>=9)){
        int pos=clamp(subtitle_y-dy,0,subtitle_max);
        lv_obj_set_y(subtitle_label,-pos);
        if(!down) subtitle_y=pos;
        return;
    }
    if(down) {
        if(page==RECENTS && cards[1] && grab_y<H-38){
            if(ax>ay){
                dx=clamp(dx,-card_gap,card_gap);
                if(move_cards(dx))return;
                for(int i=0;i<3;i++) if(cards[i]) lv_obj_set_x(cards[i],card_x[i]+dx);
                lv_obj_set_y(cards[1],card_y);
            }else if(ay>3 && active.op==RESUME && active.arg==center){
                if(last_dx)move_cards(0);
                moving_ready=false;
                for(int i=0;i<3;i++)if(cards[i])lv_obj_set_x(cards[i],card_x[i]);
                lv_obj_set_y(cards[1],card_y+clamp(dy,-150,0));
            }
        }
        handle_hold();
        return;
    }
    if(page==SUN&&sd_view==SD_IDLE&&dy<-32&&ay>ax){go(HOME);return;}
    if((page==HOME || native_control_active() || (page==SUN && sd_view==SD_IDLE))&&dy>=46&&ay>ax){
        widget_route(WG_NOTICES);return;
    }
    if(native_control_active()&&ax>=40&&ax>ay){native_render(dx<0?QG_CONTROL_NEXT:QG_CONTROL_PREV);return;}
    if(page==SUN&&ax>=40&&ax>ay){sd_step(dx<0?1:-1);return;}
    if(grab_y>=H-38 && dy<-32 && ay>ax){dispatch(TASKS,0);return;}
    if(page==RECENTS && (ax>9 || ay>9)){
        int next=center;
        if(ax>=40&&ax>ay) next=clamp(task_index(dx>0?0:2),0,s->recent_count-1);
        else if(dy<-48 && ay>ax && active.op==RESUME && active.arg==center){
            dispatch(DISMISS,center);return;
        }
        if(center==next && move_cards(0))return;
        center=next;
        draw();return;
    }
    if(last_dx)move_cards(0);
    if(ax>=40 && ax>ay && (page==LIBRARY || page==ARRANGE) && (dx<0 || grid_page>0)){dispatch(GRID_STEP,dx<0?1:-1);return;}
    if(ax>=40 && ax>ay && page==MANAGE && (dx<0 || market_offset>0)){dispatch(STORE_PAGE,dx<0?1:-1);return;}
    if(ax>=40 && ax>ay && page==READ_CARD && (dx<0 || card_index>0)){dispatch(CARD_STEP,dx<0?1:-1);return;}
    if(ax>=40 && ax>ay && extra_swipe(dx<0?1:-1))return;
    if(ax>=40 && ax>ay && page==HOME && dx<0){
#ifndef ESP_PLATFORM
        if(!getenv("QG_WIDGET_PREVIEW")){go(LIBRARY);return;}
#endif
        widgets_goto(1);return;
    }
    if(ax>=40 && ax>ay && dx>0 && page!=HOME){dispatch(GO_BACK,0);return;}
    if(ax<14&&ay<14) dispatch(active.op,active.arg);
}

#ifdef QG_HOST_PULSE
static void pulse_poll(void)
{
    bool active=page==NATIVE&&!sleeping&&qg_native_pulse();
    uint8_t surface=0;
    if(!sleeping){
        if(native_control_active())surface=17;
        else if(active)surface=planned;
        else if(page==HOME&&widget_page)surface=15;
        else if(page==SUN)surface=sd_view==SD_IDLE?16:
            sd_view==SD_NOTICES||sd_view==SD_DETAIL?18:17;
    }
    qg_link_page(surface,net.connected&&!net.portal?net.ip:"");
    if(pressed)return;
    bool asking=qg_link_pending();
    bool redraw=asking!=pulse_asked||pulse.paired!=qg_link_paired()||pulse.wifi_enabled!=qg_link_wifi();
    pulse.paired=qg_link_paired();pulse.wifi_enabled=qg_link_wifi();
    if(active && asking&&!pulse_asked){pulse_panel=1;last_input=now_ms;}
    if(active && !asking && pulse_asked && pulse.paired)pulse_panel=0;
    pulse_asked=asking;
    if(!pulse.paired&&pulse_arrival){
        pulse_arrival=0;pulse.link=0;
        memset(&pulse.data,0,sizeof pulse.data);pulse_history_clear();
    }
    uint32_t age=pulse_arrival?(now_ms-pulse_arrival)/1000:QG_UNKNOWN;
    bool expired=pulse.link && (age>=5 || (pulse.link==2&&!pulse.wifi_enabled));
    if(expired){pulse.link=0;redraw=true;pulse_history_clear();}
    pulse.age_s=age;
    qg_sample_t sample;
    uint8_t link;
    bool received=qg_link_fetch(&sample,&link);
    if(received&&pulse.paired&&(link==1||pulse.wifi_enabled)){
        bool transition=!pulse.link || pulse.data.flags!=sample.flags || pulse.data.task[0].id!=sample.task[0].id ||
            pulse.data.task[0].speed_kind!=sample.task[0].speed_kind;
        pulse_record(&sample);
        pulse.link=link;
        if(transition)redraw=true;
    }
    if(active && (redraw||(received&&!pulse_panel))){
        pulse_erase=redraw;
        native_render(QG_ACTION_PULSE);
        if(received)lv_refr_now(lv_display_get_default());
    }
    if(received)qg_link_finish(((active&&page==NATIVE&&!pulse_panel)||surface>=15)&&pulse.link!=0);
    if(active && (asking||(pulse.link==1&&(pulse.data.flags&1u))))last_input=now_ms;
}
#endif

void ui_update(const system_info_t *info,int64_t now)
{
    now_ms=now;
    bool clock_changed=info->rtc_valid!=sys.rtc_valid || info->local.tm_min!=sys.local.tm_min ||
                     info->local.tm_hour!=sys.local.tm_hour || info->local.tm_mday!=sys.local.tm_mday;
    bool status_changed=info->battery!=sys.battery || info->charging!=sys.charging || ((page==DEVICE || page==MANAGE || page==DETAIL || (page==EXTRA && (view==STORAGE||view==HUB))) &&
        (info->sd_checked!=sys.sd_checked || info->sd_ok!=sys.sd_ok || info->sd_free!=sys.sd_free ||
         info->fault!=sys.fault || info->rtc_valid!=sys.rtc_valid));
    sys=*info;
    poll_services();
#ifdef QG_HOST_PULSE
    pulse_poll();
#endif
#ifdef QG_HOST_SERVICES
    if(!pressed && qg_services_poll()){
        if(page==NATIVE)native_render(QG_ACTION_SERVICE);
        qg_services_finish();
    }
#endif
    sd_poll(clock_changed);
    if(!pressed&&!sleeping&&page==HOME&&widget_page)widgets_poll(clock_changed);
    handle_hold();
    if(shell_tick(s,now)){
        sd_note("专注完成","本轮专注已完成",SD_FOCUS,APP_FOCUS,false);
        if(chime&&!(sd_prefs&SD_QUIET)) qg_audio_command(QG_CHIME,0);
        if(sleeping){sleeping=false;platform.backlight(s->prefs.brightness);}
        last_input=now;
        message("本轮专注已完成");return;
    }
    if(awake_required() || pending_native || widget_editing || market_busy || (page==BUTTONS && bp_view==BP_TEST))last_input=now;
    if(!pressed && !sleeping && page==SUN && sd_view==SD_IDLE && sd_auto_idle &&
        (!(sd_prefs&SD_POWER)||!sys.external_power)){
        if(s->prefs.sleep_s){sleeping=true;sd_photo_release();platform.backlight(0);}
        else {sd_auto_idle=false;go(HOME);last_input=now;}
    }
    // "Never off" stays lit. Only dim the idle desktop, never interrupt a foreground app.
    unsigned timeout=s->prefs.sleep_s;
    if(!timeout && sys.external_power && (sd_prefs&SD_POWER) && (page==HOME || (page==SUN && sd_view==SD_IDLE)))timeout=120;
    if(!pressed && !sleeping && timeout && now-last_input>=(int64_t)timeout*1000){
        if(page==EXTRA && view==ASSISTANT)voice_leave(false);
        if(sys.external_power&&(sd_prefs&SD_POWER)){
            if(page!=SUN||sd_view!=SD_IDLE){
                sd_auto_idle=true;sd_show(SD_IDLE);
            }else if(!sd_auto_idle){sd_auto_idle=true;sd_lamp();}
        }else{
            if(page==SUN)sd_photo_release();
            sleeping=true;platform.backlight(0);
        }
    }
    if(sleeping) return;
    if(!pressed && notice && now>=notice_end){ notice=NULL;draw();return; }
    if(status_changed && !pressed){draw();return;}
    if(clock_changed && ((showing_snapshot && page==HOME) || page==TIME_VIEW)){draw();return;}
    if(clock_changed) refresh_clock();
    refresh_timer();
}

void ui_init(shell_model_t *state,const ui_platform_t *ops,int64_t now)
{
    s=state;platform=*ops;
    root=lv_screen_active();
    lv_obj_remove_style_all(root);
    lv_obj_set_style_bg_opa(root,255,0);
    lv_obj_set_style_bg_color(root,col(BG),0);
    lv_obj_set_scrollable(root,false);
    for(int i=0;i<QG_ICON_COUNT;i++){
        icons[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,
            .w=50,.h=50,.stride=200},.data_size=QG_ICON_BYTES,.data=icons_start+i*QG_ICON_BYTES};
    }
    for(int i=0;i<2;i++){
        int w=i?320:480;
        walls[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
            .w=w,.h=i?480:320,.stride=w*2},.data_size=320*480*2,.data=i?lake_port_start:lake_land_start};
    }
    now_ms=last_input=now;
    sys.battery=-1;
    services_init();
    widgets_init();sd_init();buttons_init();
#ifndef ESP_PLATFORM
    if(!getenv("QG_WIDGET_PREVIEW"))widget_page=0;
#endif
#ifdef QG_HOST_PULSE
    pulse_history_clear();
#endif
    go(HOME);
}

#ifdef QG_DIAGNOSTICS
void ui_setup_network(void)
{
    open_app(APP_SETTINGS);
    enter(WIFI);
    enter(PORTAL);
}
#endif

#ifdef QG_NATIVE_TEST
void ui_bench_open(bool builtin){run_builtin=builtin;open_app(11);}
void ui_bench_exit(void){
    go(HOME);native_forget(11);shell_close(s,11);
    run_builtin=false;
}
const char *ui_bench_value(void){return native_value;}
#endif

#ifdef QG_SERVICE_TEST
void ui_service_test_open(void){pending_native=12;ui_launch_result(12,true);}
const char *ui_service_test_result(void){return native_value;}
void ui_service_test_close(void){go(HOME);native_forget(12);shell_close(s,12);}
void ui_compat_open(void){open_app(11);}
void ui_compat_close(void){go(HOME);native_forget(11);shell_close(s,11);}
#endif

#ifdef ESP_PLATFORM
#ifdef QG_PULSE_TEST
int ui_sd_layout(void){return page==HOME?widget_page:-1;}
void ui_sd_test(int cmd){
    sleeping=false;last_input=now_ms;sd_auto_idle=false;sd_photo_release();
    if(cmd==35 && sys.external_power && (sd_prefs&SD_POWER)){
        go(HOME);last_input=now_ms-((s->prefs.sleep_s?s->prefs.sleep_s:120)*1000LL+1);
        ui_update(&sys,now_ms);
    }else if(cmd==35||cmd==36){
        sd_auto_idle=true;sd_view=SD_IDLE;sd_scene=cmd==35?SD_COAST_VIEW:SD_LOW_VIEW;sd_night_now=sd_night();
        go(SUN);
    }else{
        go(HOME);widgets_goto(cmd<=33?cmd-30:cmd==34?0:cmd>=42&&cmd<=44?cmd-41:1);
        if(cmd==37)sleeping=true;
    }
    sd_lamp();
}
bool ui_buttons_probe(void){
    buttons_open();
    buttons_action(BP_TRY);
    if(strcmp(ui_page(),"button-test"))return false;
    for(int i=1;i<=QG_BTN_BOOT_LONG;i++)ui_button(i,now_ms);
    bool ok=!strcmp(ui_page(),"button-test")&&!sleeping;
    go(HOME);
    return ok;
}
void pulse_test_open(int id){pending_native=id;ui_launch_result(id,true);}
void pulse_test_exit(void){
    if(sleeping){sleeping=false;platform.backlight(s->prefs.brightness);}
    last_input=now_ms;
    if(page==NATIVE){app_id_t id=planned;go(HOME);native_forget(id);shell_close(s,id);}
    else go(HOME);
}
const char *pulse_test_result(void){return native_value;}
#endif
bool ui_wire_page(void){return page==EXTRA && (view==REMOTE || view==PORTAL);}
void ui_wire_apply(app_id_t id,const qg_package_t *pack,bool install)
{
    bool prior=shell_installed(s,id);
    if(prior){end_task(id);shell_close(s,id);}
    if(install){
        qg_installed.item[id]=*pack;qg_installed.mask|=QG_APP_BIT(id);
    }else{
        memset(&qg_installed.item[id],0,sizeof *pack);
        qg_installed.mask&=~QG_APP_BIT(id);
    }
    if(prior!=install)shell_deploy(s,id,install);
    if(install)sd_note(prior?"应用已更新":"应用已安装",app_title(id),SD_GRID,id,false);
    discard_desktops();
}
#endif
#ifdef QG_WIRE_TEST
void ui_wire_test_open(void){open_app(APP_SETTINGS);enter(WIFI);enter(REMOTE);}
void ui_wire_test_leave(void){go(HOME);}
void ui_wire_test_launch(void){go(HOME);open_app(12);}
bool ui_wire_demo_ready(void){return page==NATIVE && !strcmp(native_value,"READY");}
void ui_wire_test_close(void){go(HOME);native_forget(12);shell_close(s,12);}
#endif
