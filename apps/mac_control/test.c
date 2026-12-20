// Run the same ELF entry source as native host C. All callbacks are local mocks.
#include "qg_sdk.h"
#include "qg_deck.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static qg_sdk_t app;
static qg_control_t peer;
static int requests,received,widgets,keys,loaded,seen;
static struct {int x,y,w,h,id;} map[20];

static void area(int x,int y,int w,int h){
    assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=app.width&&y+h<=app.height);
}
static void fill(int x,int y,int w,int h,int r,uint32_t color){
    area(x,y,w,h);assert(r>0 && color);widgets++;
}
static void text(int x,int y,int w,int font,int align,uint32_t color,const char *s){
    area(x,y,w,font==14?17:21);assert(color && align>=0 && align<=2 && *s);
    if(!strcmp(s,"Fixture"))seen++;
    widgets++;
}
static void result(const char *s){assert(!strcmp(s,"CONTROL"));loaded++;}
static void icon(int x,int y,int glyph,uint32_t rgb){
    int side=glyph==QGM_COVER?32:24;
    area(x,y,side,side);assert(rgb);
}
static void volume(int x,int y,int w){area(x,y,w,40);}
static void tap(int x,int y,int w,int h,int key){
    area(x,y,w,h);assert(keys<20);
    map[keys].x=x;map[keys].y=y;map[keys].w=w;map[keys].h=h;map[keys].id=key;
    keys++;
}
static void request(int code){requests++;received=code;}
static void event(int key,int expected){
    requests=received=0;app.action=key;qg_app(&app);
    assert(requests==(expected!=0)&&received==expected);
}
static void press(int x,int y,int expected){
    int key=0;
    for(int i=0;i<keys;i++)if(x>=map[i].x&&x<map[i].x+map[i].w&&y>=map[i].y&&y<map[i].y+map[i].h){
        assert(!key);key=map[i].id;
    }
    assert(key);event(key,expected);
}
static void check(int w,int profile,int locked){
    app=(qg_sdk_t){.width=w,.height=(w==480?320:480)-44,.box=fill,.text=text,.result=result,.control=&peer};
    peer=(qg_control_t){.version=1,.flags=locked?QGM_LOCKED:QGM_PLAYING|QGM_FOCUSED,
                       .link=1,.profile=profile,.icon=icon,.tap=tap,.volume=volume,.request=request};
    memcpy(peer.keys,qg_deck_defaults[profile],sizeof peer.keys);strcpy(peer.title,"Fixture");
    peer.pending=peer.keys[0];
    seen=widgets=keys=loaded=0;event(0,0);
    assert(keys==16&&widgets<=48&&loaded==1&&seen==!locked);
    press(30,22,QGM_CONNECTION);press(w-30,22,QGM_EDIT);
    int cols=w==480?4:2,cw=(w-18)/cols,ch=(app.height-88)/(8/cols);
    for(int i=0;i<8;i++)press(13+(i%cols)*cw+cw/2,48+(i/cols)*ch+ch/2,peer.keys[i]);
    for(int i=0;i<3;i++)press(w/2+(i-1)*(w==480?55:46),21,QGM_PROFILE+i);
    press(29,app.height-20,QGM_MUTE);press(w-34,app.height-20,QGM_PLAY);
    press(w-104,app.height-20,QGM_MEDIA);
    event(QG_CONTROL_NEXT,QGM_PROFILE+(profile+1)%3);
    event(QG_CONTROL_PREV,QGM_PROFILE+(profile+2)%3);
    event(-1,0);event(999,0);
    for(int id=QG_CMD_BUILD;id<=QG_CMD_SLEEP;id++){
        peer.keys[0]=id;keys=seen=widgets=loaded=0;
        event(0,0);assert(keys==16&&widgets<=48&&loaded==1&&seen==!locked);
        press(40,90,id);
    }
    for(int id=0;id<4;id++){
        peer.keys[0]=id;press(40,90,0);
    }
    peer.keys[0]=QGM_SLEEP+1;press(40,90,0);
    peer.version++;event(QG_CONTROL_NEXT,0);
}
int main(void){
    for(int p=0;p<3;p++)for(int l=0;l<2;l++){check(480,p,l);check(320,p,l);}
    puts("PASS: Mac control, both orientations, all profiles, 16 targets, media, editing, stale IDs and redaction");
}
