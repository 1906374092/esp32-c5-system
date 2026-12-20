// The signed TF module owns the deck, hit map, navigation and command routing.
// The OS supplies only the current profile, bounded data and system controls.
#include "qg_sdk.h"
#ifdef QG_CONTROL_PREVIEW
#define qg_app qg_control_app
#endif

enum { WHITE=0xFAFCFF,DIM=0xB0BED6,INK=0x102548,PANEL=0x1C2940,CARD=0x233249,
       MINT=0x75E8D0,GOLD=0xFFC385,BLUE=0x90C0FF,PINK=0xFAA4C0,PURPLE=0xC6AFFF };
enum { CONNECT=1,EDIT,TAB=10,SLOT=20,MUTE=30,PLAYER,PLAY };
typedef struct {const char *label,*active;uint32_t tint,flag;} shortcut_t;
static const shortcut_t shortcuts[]={
    [QGM_BUILD]={"运行构建",0,GOLD,0},{"截取区域",0,PURPLE,0},
    {"剪贴板",0,PINK,0},{"专注计时",0,PURPLE,QGM_FOCUSED},{"锁定 Mac",0,GOLD,0},
    {"音乐",0,PINK,0},{"上一首",0,BLUE,0},{"播放","暂停",MINT,QGM_PLAYING},
    {"下一首",0,BLUE,0},{"静音","取消静音",GOLD,QGM_MUTED},{"降低音量",0,BLUE,0},
    {"提高音量",0,MINT,0},{"显示桌面",0,PURPLE,0},{"麦克风",0,MINT,QGM_MIC_ON},
    {"摄像头",0,BLUE,QGM_CAMERA_ON},{"共享屏幕","停止共享",GOLD,QGM_SHARING},
    {"免打扰",0,PURPLE,QGM_QUIET},{"加入会议","退出会议",MINT,QGM_MEETING},
    {"邮件",0,PINK,0},{"备忘录",0,GOLD,0},{"显示器休眠",0,PURPLE,0}
};

static void act(const qg_control_t *c,int action)
{
    if(action==QG_CONTROL_NEXT||action==QG_CONTROL_PREV)
        c->request(QGM_PROFILE+(c->profile+(action==QG_CONTROL_NEXT?1:2))%3);
    else if(action>=TAB && action<TAB+3)c->request(QGM_PROFILE+action-TAB);
    else if(action>=SLOT && action<SLOT+8){
        int key=c->keys[action-SLOT];
        if(key>=QGM_BUILD && key<=QGM_SLEEP)c->request(key);
    }else if(action==CONNECT)c->request(QGM_CONNECTION);
    else if(action==EDIT)c->request(QGM_EDIT);
    else if(action==MUTE)c->request(QGM_MUTE);
    else if(action==PLAYER)c->request(QGM_MEDIA);
    else if(action==PLAY)c->request(QGM_PLAY);
}

void qg_app(const qg_sdk_t *a)
{
    const qg_control_t *c=a->control;
    if(!c || c->version!=QG_CONTROL_VERSION || c->profile>=3)return;
    if(a->action){act(c,a->action);return;}

    static const char *const profile[]={"常用","影音","会议"};
    int w=a->width,wide=w>a->height,locked=c->flags&QGM_LOCKED;
    c->icon(14,12,locked?QGM_LOCK:c->link?QGM_MAC_ICON:QGM_OFFLINE,c->link?MINT:DIM);
    a->text(43,15,55,14,0,WHITE,!c->link?"离线":locked?"锁定":c->link==1?"USB":"Wi-Fi");
    c->tap(0,0,85,45,CONNECT);
    int tw=wide?55:46,tx=w/2-3*tw/2+(wide?0:9);
    for(int i=0;i<3;i++){
        int selected=i==c->profile;
        if(selected)a->box(tx+i*tw,6,tw,33,11,0x34455D);
        a->text(tx+i*tw,14,tw,14,1,selected?WHITE:DIM,profile[i]);
        c->tap(tx+i*tw,0,tw,45,TAB+i);
    }
    c->icon(w-45,10,QGM_EDIT_ICON,WHITE);
    c->tap(w-54,1,42,42,EDIT);
    c->icon(w-76,11,QGM_RECEIPT,MINT);

    int bottom=a->height-40,cols=wide?4:2,cw=(w-18)/cols,ch=(bottom-48)/(8/cols);
    for(int i=0;i<8;i++){
        int id=c->keys[i];
        if(id<QGM_BUILD||id>QGM_SLEEP)continue;
        const shortcut_t *k=&shortcuts[id];
        int on=(c->flags&k->flag)!=0,accent=on||(c->profile==0&&i==0);
        int x=13+(i%cols)*cw,y=48+(i/cols)*ch;
        a->box(x,y,cw-8,ch-8,17,accent?k->tint:CARD);
        c->icon(x+(cw-8)/2-12,y+(ch-8)/2-26,id==QGM_PLAY&&on?QGM_PAUSE_ICON:id,
                accent?INK:k->tint);
        a->text(x,y+ch/2+3,cw-8,14,1,accent?INK:WHITE,on&&k->active?k->active:k->label);
        if(c->pending==id)a->box(x+cw-25,y+10,6,6,3,accent?INK:k->tint);
        c->tap(x,y,cw-8,ch-8,SLOT+i);
    }

    int width=(w-34)/2,x=w-width-13,start=x+(wide?47:10);
    a->box(13,bottom,width,40,14,PANEL);
    c->volume(13,bottom,width);
    c->tap(11,bottom,39,40,MUTE);
    a->box(x,bottom,width,40,14,PANEL);
    if(wide)c->icon(x+5,bottom+4,QGM_COVER,WHITE);
    a->text(start,bottom+11,x+width-43-start,14,0,WHITE,c->title[0]&&!locked?c->title:"Mac 音乐");
    c->tap(x,bottom,width-42,40,PLAYER);
    c->icon(x+width-34,bottom+8,c->flags&QGM_PLAYING?QGM_PAUSE_ICON:QGM_PLAY,MINT);
    c->tap(x+width-43,bottom,42,40,PLAY);
    a->result("CONTROL");
}
