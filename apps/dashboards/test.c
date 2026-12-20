// Host-only, deterministic telemetry. No credentials, private data, hardware or network needed.
#include "dash.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void test_mac(const qg_sdk_t *);
void test_codex(const qg_sdk_t *);
static void (*app)(const qg_sdk_t *);
static qg_sdk_t ui;
static qg_pulse_t p;
static dash_t state;
static char result[32],captions[2800];
static int keys[32],objects,charts,setting_calls,max_objects;
typedef struct {int x,y,w,h;} rect_t;
static rect_t area[32];

static void count(int x,int y,int w,int h)
{
    assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=ui.width&&y+h<=ui.height);
    ++objects;
    if(objects>max_objects) max_objects=objects;
    assert(objects<=48);
}
static void box(int x,int y,int w,int h,int r,uint32_t rgb)
{
    (void)rgb;assert(r>=0);
    count(x,y,w,h);
}
static void append(const char *str)
{
    assert(str&&strlen(str)<256&&strlen(captions)+strlen(str)+2<sizeof captions);
    strcat(captions,str);strcat(captions,"|");
}
static void text(int x,int y,int w,int px,int align,uint32_t rgb,const char *str)
{
    (void)rgb;
    count(x,y,w,px==14?17:px==18?21:px==24?30:px==32?35:52);
    assert(align>=LEFT&&align<=RIGHT);
    append(str);
}
static void tap(int x,int y,int w,int h,int action)
{
    assert(w>=44&&h>=44&&x>=0&&y>=0&&x+w<=ui.width&&y+h<=ui.height);
    assert(action>0&&action<32&&(!keys[action]||action==TAB_QUOTA));
    for(int i=1;i<32;i++) if(keys[i]){
        rect_t r=area[i];
        assert(r.x+r.w<=x||x+w<=r.x||r.y+r.h<=y||y+h<=r.y);
    }
    keys[action]=1; area[action]=(rect_t){x,y,w,h};
}
static void button(int x,int y,int w,int h,int r,int key,uint32_t bg,uint32_t fg,int px,const char *str)
{
    (void)fg;(void)px;
    tap(x,y,w,h,key);box(x,y,w,h,r,bg);append(str);
}
static void chart(int x,int y,int w,int h,int kind,int value,uint32_t color)
{
    (void)color;
    count(x,y,w,h);
    assert(kind>=QG_SPEED_CHART&&kind<=QG_DISK_ICON&&value>=0&&value<=100);
    charts|=1<<kind;
}
static void emitted(const char *s){snprintf(result,sizeof result,"%s",s);}
static void settings(void){++setting_calls;}
static void show(int action,const char *expected)
{
    if(action>0) assert(keys[action]);
    memset(keys,0,sizeof keys);
    objects=charts=setting_calls=0;
    captions[0]=result[0]=0;
    ui.action=action;
    app(&ui);
    if(action==SETTINGS_ACTION) assert(setting_calls==1);
    else assert(!setting_calls&&objects&&result[0]&&!strcmp(result,expected));
}
static void has(const char *s){if(!strstr(captions,s)){fprintf(stderr,"Missing %s in %s\n",s,captions);assert(0);}}
static void lacks(const char *s){assert(!strstr(captions,s));}
static void start(int width,void(*entry)(const qg_sdk_t*))
{
    app=entry;
    const char *name=app==test_mac?"MAC":"CODEX";
    state=(dash_t){0};
    p=(qg_pulse_t){
        .paired=1,.link=1,.age_s=1,.speed_mean_x10=728,.speed_peak_x10=951,.speed_count=15,
        .tz_minutes=480,.unix_s=1800010000,.chart=chart,.tap=tap,.settings=settings,
        .data={
            .flags=ALWAYS_ON|SYSTEM_ENABLED|EVENTS_ENABLED|QUOTA_ENABLED,
            .cpu=26,.user=19,.system=7,.mem_used_mib=18842,.mem_total_mib=32768,.pressure=0,.swap_mib=384,
            .down_kib_s=2458,.up_kib_s=86,.disk_free_gib=218,.disk_total_gib=512,.battery=86,.ac=1,.thermal=0,
            .quota={{65,300,1800017100},{40,10080,1800110000}},
            .task={{7,1,402,863,12480,1800009998,1},{5,3,213,QG_UNKNOWN,283,1800009754,0},{3,5,191,QG_UNKNOWN,6230,1800009341,0}},
            .interval_ms={3000,0,0}
        }
    };
    ui=(qg_sdk_t){.abi=QG_ABI,.width=width,.height=width==480?276:436,.state=&state,
        .box=box,.text=text,.button=button,.format=snprintf,.result=emitted};
    show(0,"UNSUPPORTED");
    ui.pulse=&p;
    p.paired=0;show(0,"PAIR");show(SETTINGS_ACTION,NULL);
    p.paired=1;p.link=0;show(0,"OFFLINE");show(LINK,"SYNC");show(BACK,"OFFLINE");
    p.link=1;show(QG_ACTION_PULSE,name);show(LINK,"SYNC");has("USB");
    p.link=2;show(QG_ACTION_PULSE,"SYNC");has("Wi-Fi");show(SETTINGS_ACTION,NULL);show(0,"SYNC");show(BACK,name);
}
static void mac_pages(void)
{
    has("26%");has("18.4 GB");has("2.4 MB/s");has("218 GB");
    assert((charts&(1<<QG_CPU_CHART))&&(charts&(1<<QG_CPU_DIAL)));
    show(POWER,"POWER");has("86%");show(BACK,"MAC");
    show(CPU,"CPU");has("74%");show(BACK,"MAC");
    show(RAM,"RAM");has("32.0 GB");show(BACK,"MAC");
    show(NET,"NET");has("86 KB/s");show(BACK,"MAC");
    show(DISK,"DISK");has("294 GB");has("42.6%");show(BACK,"MAC");
    p.data.battery=QG_UNKNOWN;p.data.ac=QG_UNKNOWN;
    p.data.cpu=QG_UNKNOWN;p.data.mem_total_mib=0;p.data.disk_free_gib=QG_UNKNOWN;
    show(QG_ACTION_PULSE,"MAC");has("电源与散热");lacks("4294967295");
    p.data.flags=0;show(QG_ACTION_PULSE,"DISABLED");
}
static void codex_pages(void)
{
    has("86.3");has("实时估算");has("12,480");has("65%");assert(charts&(1<<QG_SPEED_CHART));
    show(SPEED,"SPEED");has("95.1");has("72.8");show(BACK,"CODEX");
    show(TASK_ONE,"TASK");has("任务 07");show(BACK,"CODEX");
    show(TAB_TASKS,"TASKS");show(TASK_TWO,"TASK");has("请在 Mac 上查看");
    qg_task_t tmp=p.data.task[1];p.data.task[1]=p.data.task[2];p.data.task[2]=tmp;
    show(QG_ACTION_PULSE,"TASK");has("任务 05");p.data.task[2].id=0;
    show(QG_ACTION_PULSE,"TASK");has("任务已离开列表");show(BACK,"TASKS");
    show(TAB_QUOTA,"QUOTA");has("5 小时额度");has("7 天额度");
    show(QUOTA_ONE,"QUOTA");has("35%");show(BACK,"QUOTA");show(QUOTA_TWO,"QUOTA");has("60%");show(BACK,"QUOTA");
    p.data.quota[0].remaining=QG_UNKNOWN;show(TAB_MAIN,"CODEX");has("7 天剩余");has("40%");
    p.data.task[0].speed_kind=3;p.data.interval_ms[0]=7421;
    show(QG_ACTION_PULSE,"CODEX");has("区间均速");has("7.4 秒");lacks("实时估算");
    show(SPEED,"SPEED");has("推理与工具");show(BACK,"CODEX");
    p.data.task[0].speed_kind=2;
    show(QG_ACTION_PULSE,"CODEX");has("上次请求均速");assert(!(charts&(1<<QG_SPEED_CHART)));
    show(SPEED,"SPEED");has("等待时间");show(BACK,"CODEX");
    p.data.task[0].speed_kind=1;
    for(int i=2;i<=9;i++){
        p.data.task[0].state=i;
        show(QG_ACTION_PULSE,"CODEX");lacks("86.3");assert(!(charts&(1<<QG_SPEED_CHART)));
    }
    p.data.flags|=LOCKED;
    show(QG_ACTION_PULSE,"LOCKED");lacks("12,480");lacks("40%");lacks("86.3");
    p.data.flags=EVENTS_ENABLED;p.data.task[0].id=0;show(QG_ACTION_PULSE,"EMPTY");
    show(TAB_QUOTA,"QUOTA");has("未启用账户额度");
    p.data.flags=0;show(TAB_MAIN,"DISABLED");
    p.link=0;show(QG_ACTION_PULSE,"OFFLINE");lacks("12,480");
}
int main(void)
{
    for(int w=320;w<=480;w+=160){
        start(w,test_mac);mac_pages();
        start(w,test_codex);codex_pages();
    }
    printf("PASS: dashboards, sensor bounds, privacy, navigation, rates and offline states, max %d widgets\n",max_objects);
}
