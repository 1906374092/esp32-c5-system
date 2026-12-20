// No transcript is sent to this app. Only the current anonymous task summaries
// and their measurements live in the host snapshot.
#include "dash.h"

static int task_ok(const qg_task_t *t) { return t->id && t->id!=QG_UNKNOWN; }
static int quota_ok(const qg_quota_t *q) { return q->remaining<=100; }
static const char *status(u32 state)
{
    switch(state){
    case 1: return "正在生成";
    case 2: return "执行工具";
    case 3: return "等待批准";
    case 4: return "等待输入";
    case 5: return "本轮结束";
    case 6: return "已中断";
    case 7: return "本轮已开始";
    case 8: return "收到审批请求";
    case 9: return "上次请求";
    default: return "最近活动";
    }
}
static u32 speed_kind(const qg_sample_t *s,int i)
{
    const qg_task_t *t=&s->task[i];
    if(!task_ok(t)||t->speed_x10==QG_UNKNOWN) return 0;
    if(t->speed_kind==1) return t->state==1?1:0;
    if(t->speed_kind==3&&(!s->interval_ms[i]||s->interval_ms[i]==QG_UNKNOWN)) return 0;
    return t->speed_kind<=3?t->speed_kind:0;
}
static void duration(ui_t *a,char *b,u32 seconds)
{
    if(seconds==QG_UNKNOWN) a->format(b,32,"--");
    else if(seconds>=3600) a->format(b,32,"%uh %02um",(unsigned)(seconds/3600),(unsigned)(seconds/60%60));
    else a->format(b,32,"%02u:%02u",(unsigned)(seconds/60),(unsigned)(seconds%60));
}
static void interval(ui_t *a,char *b,u32 ms)
{
    if(ms==QG_UNKNOWN||!ms) a->format(b,32,"--");
    else if(ms<1000) number(a,b,ms," ms");
    else tenths(a,b,(ms/100)+(ms%100>=50)," 秒");
}
static void tokens(ui_t *a,char *b,u32 v)
{
    if(v==QG_UNKNOWN||v<1000) number(a,b,v,"");
    else if(v<1000000) a->format(b,32,"%u,%03u",(unsigned)(v/1000),(unsigned)(v%1000));
    else a->format(b,32,"%u,%03u,%03u",(unsigned)(v/1000000),(unsigned)(v/1000%1000),(unsigned)(v%1000));
}
static void age(ui_t *a,char *b,u32 ts)
{
    u32 now=a->pulse->unix_s;
    if(!ts||ts==QG_UNKNOWN||!now||now==QG_UNKNOWN||ts>now+5) a->format(b,32,"--");
    else if(ts>=now) a->format(b,32,"刚刚");
    else if(now-ts<60) number(a,b,now-ts," 秒前");
    else if(now-ts<3600) number(a,b,(now-ts)/60," 分钟前");
    else if(now-ts<86400) number(a,b,(now-ts)/3600," 小时前");
    else number(a,b,(now-ts)/86400," 天前");
}
static void window_name(ui_t *a,char *b,u32 m)
{
    if(!m||m==QG_UNKNOWN) a->format(b,32,"账户");
    else if(m%1440==0) number(a,b,m/1440," 天");
    else if(m%60==0) number(a,b,m/60," 小时");
    else number(a,b,m," 分钟");
}
static void reset_time(ui_t *a,char *b,u32 ts)
{
    u32 now=a->pulse->unix_s;
    if(!ts||ts==QG_UNKNOWN||!now||now==QG_UNKNOWN){a->format(b,32,"未提供");return;}
    if(ts<=now){a->format(b,32,"等待更新");return;}
    int delta=a->pulse->tz_minutes*60;
    u32 local=ts+delta,days=local/86400-(now+delta)/86400;
    unsigned hh=local/3600%24,mm=local/60%60;
    if(days<2) a->format(b,32,"%s %02u:%02u",days?"明天":"今天",hh,mm);
    else a->format(b,32,"%u 天后 %02u:%02u",(unsigned)days,hh,mm);
}
static void tabs(ui_t *a,int tab,const qg_sample_t *s)
{
    int land=wide(a),w=land?60:98,x=land?145:13,y=land?3:48;
    brand(a,QG_CODEX_ICON,"Codex",MINT);
    for(int i=0;i<3;++i){
        int left=x+i*w,key=TAB_MAIN+i;
        a->pulse->tap(left,y,w,44,key);
        a->text(left,y+13,w,14,CENTER,tab==key?MINT:SUB,i==0?"总览":i==1?"任务":"额度");
        if(tab==key) a->box(left+w/2-10,y+35,20,3,2,MINT);
    }
    if(s->flags!=QG_UNKNOWN&&(s->flags&EVENTS_ENABLED)&&!(s->flags&LOCKED)){
        for(int i=0;i<3;++i){
            u32 st=s->task[i].state;
            if(task_ok(&s->task[i])&&(st==3||st==4||st==8)){
                a->box(x+w*3/2+17,y+8,5,5,3,SUN);
                break;
            }
        }
    }
}
static int header_end(ui_t *a,int details){return wide(a)||details?51:97;}

static void speed_card(ui_t *a,int detail)
{
    const qg_pulse_t *p=a->pulse;
    const qg_sample_t *s=&p->data;
    const qg_task_t *t=&s->task[0];
    int land=wide(a),x=13,y=header_end(a,detail),w=a->width-26,h=land?137:218;
    u32 kind=speed_kind(s,0);
    int series=kind==1||kind==3;
    tile(a,x,y,w,h,17,detail?0:SPEED,SEA);
    const char *title=kind==3?"区间均速":kind==2?"上次请求均速":kind==1&&detail?"近 3 秒均速":"输出速度";
    a->text(x+16,y+14,kind==2?156:95,14,LEFT,0xD0F3EC,title);
    if(series){
        int dx=kind==1&&detail?99:84;
        a->box(x+dx,y+10,72,25,7,LEAF);
        a->text(x+dx,y+14,72,14,CENTER,MINT,kind==1?"实时估算":"含推理");
    }
    char b[32],v[32];
    if(kind) tenths(a,b,t->speed_x10,"");
    else a->format(b,sizeof b,"--");
    int px=kind&&t->speed_x10>=10000?24:kind&&t->speed_x10>=1000?32:48;
    int dy=px==48?42:px==32?53:59;
    a->text(x+15,y+dy,132,px,LEFT,FG,b);
    a->text(x+140,y+69,58,14,LEFT,0xA0EBD9,"tok/s");
    if(kind==3){
        age(a,b,t->stamp);
        interval(a,v,s->interval_ms[0]);
    }else{
        duration(a,b,t->elapsed_s);
        a->format(v,sizeof v,"%s",status(t->state));
    }
    a->box(x+16,y+109,6,6,3,series?MINT:SUN);
    if(kind==3) a->format(v,sizeof v,"更新于 %s",b);
    else if(kind==1) a->format(v,sizeof v,"正在生成  ·  %s",b);
    a->text(x+28,y+103,land?165:w-42,14,LEFT,0xBEDDD9,v);
    int gx=land?x+205:x+15,gy=land?y+15:y+129;
    int gw=land?234:w-30,gh=land?80:51;
    if(series&&p->speed_count){
        p->chart(gx,gy,gw,gh,QG_SPEED_CHART,0,MINT);
        if(kind==3){
            interval(a,b,s->interval_ms[0]);
            a->format(v,sizeof v,"上次间隔 %s",b);
        }else a->format(v,sizeof v,"近 30 秒");
        a->text(gx,gy+gh+8,gw-44,14,LEFT,0xA9CECD,v);
        a->text(gx+gw-44,gy+gh+8,44,14,RIGHT,0xA9CECD,"最新");
    }else{
        if(kind==2||kind==3){
            interval(a,b,s->interval_ms[0]);
            a->format(v,sizeof v,"%s %s",kind==2?"总耗时":"间隔",b);
        }else a->format(v,sizeof v,"%s",kind?"正在采样":t->state==3||t->state==4?"请在 Mac 上处理":
                       t->state==2?"等待文本输出":"暂时没有速度数据");
        a->text(gx,gy+(land?42:26),gw,14,CENTER,SUB,v);
    }
}
static int quota_index(const qg_sample_t *s)
{
    return quota_ok(&s->quota[0])?0:1;
}
static void overview(ui_t *a)
{
    const qg_sample_t *s=&a->pulse->data;
    const qg_task_t *t=s->task;
    char b[32],v[32];
    int land=wide(a),y=land?197:324,h=a->height-y,w=(a->width-35)/2;
    int icon=land?48:34,iy=y+(land?15:8);
    speed_card(a,0);
    for(int i=0;i<2;++i){
        int x=13+i*(w+9),ix=x+w-icon-(land?12:9);
        tile(a,x,y,w,h,16,i?TAB_QUOTA:TASK_ONE,i?0x242C4B:0x1D304A);
        if(i==0){
            a->format(v,sizeof v,"%s",t->speed_kind==2?"上次输出":"本轮输出");
            tokens(a,b,t->output_tokens);
            a->pulse->chart(ix,iy,icon,icon,QG_TOKEN_ICON,0,SKY);
        }else{
            const qg_quota_t *q=&s->quota[quota_index(s)];
            if((s->flags&QUOTA_ENABLED)&&quota_ok(q)){
                window_name(a,b,q->minutes);
                a->format(v,sizeof v,"%s剩余",b);
                number(a,b,q->remaining,"%");
                a->pulse->chart(ix,iy,icon,icon,QG_QUOTA_RING,q->remaining,LILAC);
            }else{
                a->format(v,sizeof v,"账户额度");
                a->format(b,sizeof b,"--");
            }
        }
        a->text(x+13,y+(land?11:43),w-22,14,LEFT,SUB,v);
        int compact=!i&&t->output_tokens!=QG_UNKNOWN&&t->output_tokens>=1000000;
        a->text(x+13,y+(land?34:66),w-(land?78:24),compact?18:24,LEFT,FG,b);
    }
}
static void speed_detail(ui_t *a)
{
    const qg_pulse_t *p=a->pulse;
    const qg_task_t *t=&p->data.task[0];
    u32 kind=speed_kind(&p->data,0);
    page_title(a,"速度详情");
    speed_card(a,1);
    int land=wide(a),y=land?197:278,h=a->height-y,w=(a->width-42)/3;
    char b[32];
    for(int i=0;i<3;++i){
        int x=13+i*(w+8);
        const char *title;
        if(kind==1){
            title=i==0?"30 秒均速":i==1?"30 秒峰值":"本轮输出";
            if(i<2) tenths(a,b,p->speed_count?(i?p->speed_peak_x10:p->speed_mean_x10):QG_UNKNOWN,"");
            else tokens(a,b,t->output_tokens);
        }else if(kind==2||kind==3){
            title=i==0?(kind==2?"上次输出":"本轮输出"):i==1?(kind==2?"总耗时":"采样间隔"):"包含";
            if(i==0) tokens(a,b,t->output_tokens);
            else if(i==1) interval(a,b,p->data.interval_ms[0]);
            else a->format(b,sizeof b,"%s",kind==2?"等待时间":"推理与工具");
        }else{
            title=i==0?"本轮输出":i==1?"当前速度":"状态";
            if(!i) tokens(a,b,t->output_tokens);
            else a->format(b,sizeof b,"%s",i==1?"--":status(t->state));
        }
        tile(a,x,y,w,h,14,0,PANEL);
        a->text(x+1,y+h/2-25,w-2,14,CENTER,SUB,title);
        a->text(x+1,y+h/2+4,w-2,land?18:14,CENTER,FG,b);
    }
}

static void task_list(ui_t *a)
{
    const qg_sample_t *s=&a->pulse->data;
    int land=wide(a),y=header_end(a,0),h=land?69:107,w=a->width-26,shown=0;
    for(int i=0;i<3;++i){
        const qg_task_t *t=s->task+i;
        if(!task_ok(t)) continue;
        int top=y+(h+9)*shown++,cy=top+h/2,attention=t->state==3||t->state==4||t->state==8;
        int color=attention?SUN:i==0?MINT:SKY;
        tile(a,13,top,w,h,15,TASK_ONE+i,i?PANEL:SEA);
        a->box(28,cy-17,34,34,11,attention?0x483646:i?0x283C5B:LEAF);
        a->text(28,cy-11,34,18,CENTER,color,attention?"!":t->state==5?"OK":">");
        char b[32],v[32];
        a->format(b,sizeof b,"任务 %02u",(unsigned)t->id);
        a->text(74,cy-(land?11:26),112,18,LEFT,FG,b);
        u32 kind=speed_kind(s,i);
        if(kind){
            tenths(a,b,t->speed_x10," tok/s");
            a->format(v,sizeof v,"%s %s",kind==1?"估算":kind==2?"请求":"区间",b);
        }else age(a,v,t->stamp);
        a->text(land?175:74,cy+(land?-9:10),land?149:210,14,land?RIGHT:LEFT,SUB,v);
        a->text(a->width-147,cy-(land?9:24),113,14,RIGHT,color,status(t->state));
        a->text(a->width-34,cy-12,18,18,CENTER,SUB,"›");
    }
    if(!shown) empty(a,y,"还没有任务","等待 Mac 上的新活动");
}
static void task_detail(ui_t *a,u32 id)
{
    const qg_sample_t *s=&a->pulse->data;
    int i=0;
    for(;i<3;++i) if(task_ok(&s->task[i])&&s->task[i].id==id) break;
    if(i>=3){page_title(a,"任务详情");empty(a,51,"任务已离开列表","返回查看最新活动");return;}
    const qg_task_t *t=&s->task[i];
    char b[32];
    a->format(b,sizeof b,"任务 %02u",(unsigned)t->id);
    page_title(a,b);
    sheet(a);
    row(a,0,"当前状态",status(t->state),t->state==3||t->state==4||t->state==8?SUN:MINT);
    tokens(a,b,t->output_tokens);
    row(a,1,t->speed_kind==2?"上次请求输出":"本轮输出 Token",b,FG);
    u32 kind=speed_kind(s,i);
    if(kind) tenths(a,b,t->speed_x10," tok/s");
    else a->format(b,sizeof b,"--");
    row(a,2,kind==3?"区间均速 · 含推理":kind==2?"请求均速 · 含等待":"可见输出估算",b,SKY);
    if(t->state==3||t->state==4||t->state==8) row(a,3,"操作","请在 Mac 上查看",SUN);
    else{
        age(a,b,t->stamp);
        row(a,3,"最近活动",b,SUB);
    }
}
static void quotas(ui_t *a)
{
    const qg_sample_t *s=&a->pulse->data;
    int land=wide(a),y=header_end(a,0),h=land?108:165,w=a->width-26,shown=0;
    for(int i=0;i<2;++i){
        const qg_quota_t *q=&s->quota[i];
        if(!quota_ok(q)) continue;
        int top=y+(h+9)*shown++,cy=top+h/2,color=i?LILAC:MINT;
        tile(a,13,top,w,h,16,QUOTA_ONE+i,PANEL);
        char b[32],v[32];
        int size=land?62:50;
        a->pulse->chart(27,cy-size/2,size,size,QG_QUOTA_RING,q->remaining,color);
        window_name(a,b,q->minutes);
        a->format(v,sizeof v,"%s额度",b);
        int x=land?106:86;
        a->text(x,cy-26,w-148,18,LEFT,FG,v);
        reset_time(a,b,q->reset);
        a->format(v,sizeof v,"重置  %s",b);
        a->text(x,cy+10,w-(land?213:123),14,LEFT,SUB,v);
        a->text(a->width-120,cy-27,90,14,RIGHT,SUB,"剩余");
        number(a,b,q->remaining,"%");
        a->text(a->width-120,cy-4,90,24,RIGHT,color,b);
    }
    if(!shown) empty(a,y,"额度未提供","请在 Mac 上检查账户与数据源");
}
static void quota_detail(ui_t *a,int i)
{
    const qg_quota_t *q=&a->pulse->data.quota[i];
    char b[32];
    page_title(a,"额度详情");
    if(!quota_ok(q)){empty(a,51,"额度未提供","请在 Mac 上检查账户与数据源");return;}
    sheet(a);
    window_name(a,b,q->minutes); row(a,0,"额度窗口",b,FG);
    number(a,b,100-q->remaining,"%"); row(a,1,"已用比例",b,SUB);
    number(a,b,q->remaining,"%"); row(a,2,"剩余比例",b,i?LILAC:MINT);
    reset_time(a,b,q->reset); row(a,3,"下次重置",b,FG);
}
void qg_app(const qg_sdk_t *a)
{
    if(!begin(a)) return;
    dash_t *d=a->state;
    const qg_sample_t *s=&a->pulse->data;
    if(!d->tab) d->tab=TAB_MAIN;
    if(s->flags==QG_UNKNOWN||s->flags&LOCKED){
        d->detail=0;
        d->task_id=0;
        brand(a,QG_CODEX_ICON,"Codex",MINT);
        empty(a,51,s->flags==QG_UNKNOWN?"等待数据":"Mac 已锁定","任务与额度已隐藏");
        a->result("LOCKED"); return;
    }
    if(d->detail>=TASK_ONE&&d->detail<=TASK_THREE&&a->action==d->detail)
        d->task_id=s->task[d->detail-TASK_ONE].id;
    if(d->tab==TAB_QUOTA){
        if(!(s->flags&QUOTA_ENABLED)){
            d->detail=0;
            tabs(a,d->tab,s);
            empty(a,header_end(a,0),"未启用账户额度","可在 Mac 伴侣中开启");
        }else if(d->detail==QUOTA_ONE||d->detail==QUOTA_TWO)
            quota_detail(a,d->detail-QUOTA_ONE);
        else {tabs(a,d->tab,s); quotas(a);}
        a->result("QUOTA");return;
    }
    if(!(s->flags&EVENTS_ENABLED)){
        d->detail=0;
        d->task_id=0;
        tabs(a,d->tab,s);
        empty(a,header_end(a,0),"未启用 Codex 事件","可在 Mac 伴侣中开启");
        a->result("DISABLED");return;
    }
    if(d->detail>=TASK_ONE&&d->detail<=TASK_THREE){
        task_detail(a,d->task_id);
        a->result("TASK");
    }else if(d->detail==SPEED&&task_ok(s->task)){
        speed_detail(a);
        a->result("SPEED");
    }else{
        d->detail=0;
        tabs(a,d->tab,s);
        if(d->tab==TAB_TASKS){task_list(a);a->result("TASKS");}
        else if(task_ok(s->task)){overview(a);a->result("CODEX");}
        else{empty(a,header_end(a,0),"还没有任务","等待 Mac 上的新活动");a->result("EMPTY");}
    }
}
