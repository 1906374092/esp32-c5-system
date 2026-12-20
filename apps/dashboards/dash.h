#pragma once
#include "qg_sdk.h"

typedef const qg_sdk_t ui_t;
enum {
    TAB_MAIN=1, TAB_TASKS, TAB_QUOTA, BACK=9, LINK, POWER, CPU, RAM, NET, DISK,
    SPEED, TASK_ONE, TASK_TWO, TASK_THREE, QUOTA_ONE, QUOTA_TWO
};
enum {
    BG=0x101A2D, FG=0xF6F9FF, SUB=0xB9CADB, MINT=0x66F3CF, SKY=0x88CFFF,
    LILAC=0xC7ACFF, SUN=0xFFC280, PANEL=0x1A2A43, RULE=0x344761,
    SEA=0x143940, LEAF=0x215153, WAVE=0x1F3354, INK=0x102A36
};
enum { LEFT, CENTER, RIGHT };

static inline int wide(ui_t *a) { return a->width > a->height; }
static inline void tile(ui_t *a,int x,int y,int w,int h,int r,int key,int bg)
{
    if(key) a->button(x,y,w,h,r,key,bg,FG,14,"");
    else a->box(x,y,w,h,r,bg);
}

static inline void page_title(ui_t *a,const char *title)
{
    a->button(8,3,44,44,15,BACK,BG,FG,24,"‹");
    a->text(56,14,a->width-148,18,LEFT,FG,title);
}
static inline void sheet(ui_t *a)
{
    tile(a,13,51,a->width-26,a->height-51,16,0,PANEL);
}
static inline void row(ui_t *a,int index,const char *label,const char *value,int color)
{
    int land=wide(a),w=a->width,h=land?56:96,y=51+h*index;
    if(index) a->box(28,y,w-56,1,0,RULE);
    a->text(29,y+(land?19:20),land?164:w-58,14,LEFT,SUB,label);
    a->text(land?197:29,y+(land?17:46),land?w-226:w-58,18,land?RIGHT:LEFT,color,value);
}
static inline void empty(ui_t *a,int start,const char *title,const char *hint)
{
    int mid=(a->height+start)/2;
    tile(a,13,start,a->width-26,a->height-start,16,0,PANEL);
    a->text(21,mid-32,a->width-42,18,CENTER,FG,title);
    a->text(21,mid+9,a->width-42,14,CENTER,SUB,hint);
}

enum { SETTINGS_ACTION=31, ALWAYS_ON=1, LOCKED=2, SYSTEM_ENABLED=4, EVENTS_ENABLED=8, QUOTA_ENABLED=16 };
typedef struct {
    uint32_t task_id;
    uint8_t detail, tab;
} dash_t;
_Static_assert(sizeof(dash_t)<=QG_STATE_BYTES,"dashboard state too large");
typedef uint32_t u32;

static inline int active(ui_t *a)
{
    const qg_pulse_t *p=a->pulse;
    return p->paired && (p->link==1 || p->link==2);
}
static inline const char *link_name(ui_t *a)
{
    return !a->pulse->paired ? "未配对" : !active(a) ? "离线" :
           a->pulse->link==1 ? "USB" : "Wi-Fi";
}
static inline void badge(ui_t *a)
{
    int x=a->width-78, on=active(a);
    a->box(x+5,22,7,7,4,on?MINT:SUN);
    a->text(x+15,16,56,14,CENTER,on?SUB:SUN,link_name(a));
    a->pulse->tap(x,3,73,44,LINK);
}
static inline void brand(ui_t *a,int kind,const char *name,int bg)
{
    a->box(15,11,29,29,9,bg);
    a->pulse->chart(18,14,23,23,kind,0,INK);
    a->text(52,14,114,18,LEFT,FG,name);
}
static inline void number(ui_t *a,char *b,u32 value,const char *suffix)
{
    if(value==QG_UNKNOWN) a->format(b,32,"--");
    else a->format(b,32,"%u%s",(unsigned)value,suffix);
}
static inline void tenths(ui_t *a,char *b,u32 v,const char *suffix)
{
    if(v==QG_UNKNOWN) a->format(b,32,"--");
    else a->format(b,32,"%u.%u%s",(unsigned)(v/10),(unsigned)(v%10),suffix);
}
static inline void sync_screen(ui_t *a)
{
    const qg_pulse_t *p=a->pulse;
    int on=active(a), w=a->width;
    page_title(a,"同步状态");
    sheet(a);
    row(a,0,"栖光伴侣",link_name(a),on?MINT:SUN);
    char age[32];
    if(p->age_s==QG_UNKNOWN) a->format(age,sizeof age,"尚无数据");
    else if(!p->age_s) a->format(age,sizeof age,"刚刚");
    else if(p->age_s<60) number(a,age,p->age_s," 秒前");
    else number(a,age,p->age_s/60," 分钟前");
    row(a,1,"上次同步",age,SUB);
    row(a,2,"接电常亮",!on||p->data.flags==QG_UNKNOWN?"--":p->data.flags&ALWAYS_ON?"已开启":"已关闭",FG);
    a->button(25,a->height-(wide(a)?51:72),w-50,46,14,SETTINGS_ACTION,0x254E72,FG,18,"连接与配对设置");
}

// Local navigation is kept across a resume. Never copy dashboard data or
// host-owned pointers into the state buffer retained by the shell.
static inline int begin(ui_t *a)
{
    if(!a->pulse||!a->pulse->tap||!a->pulse->chart||!a->pulse->settings){
        a->text(12,90,a->width-24,18,CENTER,FG,"请先更新栖光系统");
        a->result("UNSUPPORTED");
        return 0;
    }
    dash_t *d=a->state;
    if(a->action==SETTINGS_ACTION){
        a->pulse->settings();
        return 0;
    }
    if(a->action==BACK) d->detail=0;
    else if(a->action>=TAB_MAIN&&a->action<=TAB_QUOTA){
        d->detail=0;
        d->tab=a->action;
    }else if(a->action>=LINK&&a->action<=QUOTA_TWO) d->detail=a->action;
    if(d->detail==LINK){
        sync_screen(a);
        a->result("SYNC");
        return 0;
    }
    if(!active(a)){
        d->detail=0;
        int paired=a->pulse->paired;
        int w=a->width,h=a->height;
        a->text(15,15,w-30,18,LEFT,FG,"栖光伴侣");
        badge(a);
        tile(a,13,51,w-26,h-51,16,0,PANEL);
        int y=wide(a)?82:127;
        a->text(23,y,w-46,24,CENTER,FG,paired?"连接已断开":"连接你的 Mac");
        a->text(23,y+44,w-46,14,CENTER,SUB,paired?"请检查数据线或局域网":"打开栖光伴侣，通过 USB 配对");
        a->button(28,h-(wide(a)?72:108),w-56,48,15,SETTINGS_ACTION,0x244F72,FG,18,"连接与配对设置");
        a->result(paired?"OFFLINE":"PAIR");
        return 0;
    }
    badge(a);
    return 1;
}
