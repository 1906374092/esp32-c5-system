// Mac 状态 — standalone RV32 package. All input is an immutable foreground snapshot.
#include "dash.h"

static const char *thermal(u32 t)
{
    return t==0?"正常":t==1?"温热":t==2?"较热":t==3?"过热":"--";
}
static const char *pressure(u32 v)
{
    return v==0?"正常":v==1?"偏高":v==2?"较高":"--";
}
static u32 fraction(u32 part,u32 total,u32 scale)
{
    if(!total||total==QG_UNKNOWN||part>total) return QG_UNKNOWN;
    while(total>4000000){total>>=1; part>>=1;}
    return (part*scale+total/2)/total;
}
static void gib(ui_t *a,char *b,u32 mib)
{
    if(mib==QG_UNKNOWN||mib<1024) number(a,b,mib," MB");
    else tenths(a,b,(mib/1024)*10+((mib%1024)*10+512)/1024," GB");
}
static void transfer(ui_t *a,char *b,u32 kib)
{
    if(kib==QG_UNKNOWN||kib<1024) number(a,b,kib," KB/s");
    else if(kib<1024u*1024) tenths(a,b,(kib*10+512)/1024," MB/s");
    else tenths(a,b,(kib/1024*10+512)/1024," GB/s");
}
static void disk(ui_t *a,char *b,u32 value)
{
    if(value==QG_UNKNOWN||value<10000) number(a,b,value," GB");
    else tenths(a,b,(value/1024)*10+((value%1024)*10+512)/1024," TB");
}
static void details(ui_t *a,int page)
{
    const qg_sample_t *s=&a->pulse->data;
    char b[32];
    const char *title=page==POWER?"电源与散热":page==CPU?"CPU 详情":
                      page==NET?"网络详情":page==RAM?"内存详情":"启动磁盘";
    page_title(a,title);
    sheet(a);
    switch(page){
    case POWER:
        row(a,0,"供电状态",s->ac==0?"电池":s->ac==1?"电源适配器":"--",FG);
        number(a,b,s->battery<=100?s->battery:QG_UNKNOWN,"%");
        row(a,1,"电池电量",b,MINT);
        row(a,2,"系统热状态",thermal(s->thermal),s->thermal>=2&&s->thermal<=3?SUN:FG);
        row(a,3,"接电常亮",s->flags&ALWAYS_ON?"已开启":"已关闭",FG);
        break;
    case CPU:
        number(a,b,s->user<=100?s->user:QG_UNKNOWN,"%"); row(a,0,"用户",b,SKY);
        number(a,b,s->system<=100?s->system:QG_UNKNOWN,"%"); row(a,1,"系统",b,FG);
        number(a,b,s->cpu<=100?100-s->cpu:QG_UNKNOWN,"%"); row(a,2,"空闲",b,FG);
        row(a,3,"系统热状态",thermal(s->thermal),s->thermal>=2&&s->thermal<=3?SUN:MINT);
        break;
    case NET:
        transfer(a,b,s->down_kib_s); row(a,0,"下载",b,MINT);
        transfer(a,b,s->up_kib_s); row(a,1,"上传",b,FG);
        row(a,2,"同步方式",link_name(a),SKY);
        number(a,b,a->pulse->age_s," 秒前"); row(a,3,"上次同步",b,SUB);
        break;
    case RAM:
        gib(a,b,s->mem_used_mib); row(a,0,"占用估计",b,LILAC);
        gib(a,b,s->mem_total_mib); row(a,1,"物理内存",b,FG);
        gib(a,b,s->swap_mib); row(a,2,"交换空间已用",b,FG);
        row(a,3,"内存压力",pressure(s->pressure),s->pressure>0&&s->pressure<=2?SUN:MINT);
        break;
    case DISK:
        disk(a,b,s->disk_free_gib); row(a,0,"可用空间",b,SKY);
        disk(a,b,s->disk_total_gib!=QG_UNKNOWN&&s->disk_free_gib<=s->disk_total_gib?
                 s->disk_total_gib-s->disk_free_gib:QG_UNKNOWN); row(a,1,"已用空间",b,FG);
        disk(a,b,s->disk_total_gib); row(a,2,"总容量",b,FG);
        tenths(a,b,fraction(s->disk_free_gib,s->disk_total_gib,1000),"%"); row(a,3,"可用比例",b,SKY);
        break;
    }
    a->result(page==POWER?"POWER":page==CPU?"CPU":page==RAM?"RAM":page==NET?"NET":"DISK");
}
static void cpu_tile(ui_t *a,const qg_sample_t *s)
{
    int land=wide(a),w=land?188:a->width-26,h=land?225:148;
    int x=13,y=51,cx=land?x+15:x+6,cy=y+10;
    tile(a,x,y,w,h,17,CPU,WAVE);
    int valid=s->cpu<=100;
    a->pulse->chart(cx,cy,158,128,QG_CPU_DIAL,valid?(int)s->cpu:0,SKY);
    a->text(cx+20,cy+45,118,14,CENTER,0xC6E1FF,"CPU 占用");
    char b[32];
    number(a,b,valid?s->cpu:QG_UNKNOWN,"%");
    a->text(cx+12,cy+67,134,32,CENTER,FG,b);
    int gx=land?x+14:x+168,gy=land?y+143:y+42,gw=land?160:w-180;
    a->pulse->chart(gx,gy,gw,46,QG_CPU_CHART,0,SKY);
    a->text(gx,gy+53,gw,14,CENTER,SUB,"最近 60 秒");
}
static void resource(ui_t *a,int key,const qg_sample_t *s)
{
    int land=wide(a),x=land?210:13,w=a->width-x-13,h=land?69:71;
    int y=(land?51:207)+(key-RAM)*(h+(land?9:8));
    int mem=key==RAM,net=key==NET;
    int color=mem?LILAC:net?MINT:SKY;
    tile(a,x,y,w,h,15,key,PANEL);
    a->box(x+13,y+17,36,36,12,mem?0x383757:net?0x1B444A:0x233E60);
    a->pulse->chart(x+18,y+22,26,26,mem?QG_RAM_ICON:net?QG_NET_ICON:QG_DISK_ICON,0,color);
    char b[32];
    int start=x+60,space=w-74;
    a->text(start,y+(net?13:17),68,14,LEFT,0xD4DEEF,mem?"内存占用":net?"下载":"磁盘可用");
    if(mem) gib(a,b,s->mem_used_mib);
    else if(net) transfer(a,b,s->down_kib_s);
    else disk(a,b,s->disk_free_gib);
    a->text(start+64,y+(net?10:14),space-64,18,RIGHT,FG,b);
    if(net){
        transfer(a,b,s->up_kib_s);
        a->text(start,y+40,64,14,LEFT,MINT,"上传");
        a->text(start+64,y+40,space-64,14,RIGHT,MINT,b);
    }else{
        u32 width=mem?fraction(s->mem_used_mib,s->mem_total_mib,space):
                      fraction(s->disk_free_gib,s->disk_total_gib,space);
        a->box(start,y+46,space,5,3,RULE);
        if(width&&width<=(u32)space) a->box(start,y+46,(int)width,5,3,color);
    }
}
void qg_app(const qg_sdk_t *a)
{
    if(!begin(a)) return;
    dash_t *d=a->state;
    const qg_sample_t *s=&a->pulse->data;
    if(s->flags==QG_UNKNOWN||!(s->flags&SYSTEM_ENABLED)){
        brand(a,QG_MAC_ICON,"Mac 状态",SKY);
        empty(a,51,"尚未收到 Mac 指标","请在栖光伴侣中启用系统数据");
        a->result("DISABLED");
    }else if(d->detail>=POWER&&d->detail<=DISK) details(a,d->detail);
    else{
        brand(a,QG_MAC_ICON,"Mac 状态",SKY);
        int x=a->width-165;
        a->pulse->tap(x,3,82,44,POWER);
        if(s->battery<=100){
            char text[32];
            number(a,text,s->battery,"%");
            a->text(x,16,45,14,RIGHT,SUB,text);
            a->box(x+51,19,23,13,3,SUB);
            a->box(x+53,21,19,9,2,BG);
            a->box(x+75,23,2,5,1,SUB);
            if(s->battery) a->box(x+54,22,(int)(s->battery*16/100)+1,7,1,MINT);
        }else a->text(x,16,82,14,CENTER,SUB,"电源与散热");
        cpu_tile(a,s);
        resource(a,RAM,s); resource(a,NET,s); resource(a,DISK,s);
        a->result("MAC");
    }
}
