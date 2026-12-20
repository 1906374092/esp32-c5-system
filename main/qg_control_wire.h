#pragma once
// Wire parsing after authenticated decryption. Shared with the host-side tests.
#include "qg_deck.h"
#include <string.h>

enum { QG_BENCH=2048, QG_BENCH_PING=16384 };
typedef struct {
    uint64_t seq;
    char challenge[17];
    bool reply;
    qg_link_state_t value;
} qg_control_frame_t;

static bool decode(uint8_t *dst,const char *hex,size_t n)
{
    for(size_t i=0;i<n;++i){
        unsigned b=0;
        for(int j=0;j<2;++j){
            char c=*hex++;
            if(c>='0'&&c<='9')b=b*16+c-'0';
            else if(c>='a'&&c<='f')b=b*16+c-'a'+10;
            else return false;
        }
        dst[i]=b;
    }
    return true;
}

static bool qg_wire_uint(const char *s,uint64_t limit,uint64_t *out)
{
    uint64_t value=0;
    if(!*s)return false;
    while(*s){
        unsigned digit=(unsigned)*s++-'0';
        if(digit>9 || value>UINT64_MAX/10 || value*10>UINT64_MAX-digit)return false;
        value=value*10+digit;
        if(value>limit)return false;
    }
    *out=value;
    return true;
}

// Text goes to LVGL labels. Reject control bytes, malformed and overlong UTF-8.
static bool qg_wire_text(const char *word,char *out,size_t cap)
{
    if(!strcmp(word,"-")){out[0]=0;return true;}
    size_t n=strlen(word);
    if(!n || n%2 || n/2>=cap || !decode((uint8_t*)out,word,n/2))return false;
    n/=2;
    out[n]=0;
    const uint8_t *p=(const uint8_t*)out;
    for(size_t i=0;i<n;){
        unsigned c=p[i++];
        if(c<32 || c==127)return false;
        if(c<128)continue;
        if(c<0xc2 || c>0xf4)return false;
        unsigned extra=(c<0xe0?1:c<0xf0?2:3);
        if(i+extra>n)return false;
        if((c==0xe0&&p[i]<0xa0)||(c==0xed&&p[i]>=0xa0)||
           (c==0xf0&&p[i]<0x90)||(c==0xf4&&p[i]>=0x90))return false;
        while(extra--)if((p[i++]&0xc0)!=0x80)return false;
    }
    return true;
}

static bool qg_parse_control(char *p,const char *sid,qg_control_frame_t *out)
{
    char *word[16];
    memset(out,0,sizeof *out);
    if(*p!='R'&&*p!='S')return false;
    out->reply=(*p=='R');
    int count=out->reply?5:16;
    for(int i=0;i<count;i++){
        char *next=strchr(p,' ');
        if((i==count-1)!=(next==NULL) || !*p || next==p)return false;
        word[i]=p;
        if(next){*next=0;p=next+1;}
    }
    if(word[0][1] || strcmp(word[1],sid) ||
       !qg_wire_uint(word[2],UINT64_C(9999999999999999),&out->seq) || !out->seq ||
       strlen(word[3])!=16 || strspn(word[3],"0123456789abcdef")!=16)return false;
    memcpy(out->challenge,word[3],17);
    qg_link_state_t *s=&out->value;
    uint64_t n;
    if(out->reply){
        if(out->seq>UINT32_MAX || !qg_wire_uint(word[4],QG_ACK_FAILED,&n))return false;
        s->ack_status=(uint8_t)n;
        return true;
    }
    uint64_t profile,volume,pos,dur;
    if(!qg_wire_uint(word[4],32767,&n)||!qg_wire_uint(word[5],2,&profile)||
       !qg_wire_uint(word[6],255,&volume)||(volume>100&&volume!=255)||
       !qg_wire_uint(word[7],86400,&pos)||!qg_wire_uint(word[8],86400,&dur)||
       strlen(word[9])!=2*sizeof s->deck||!decode((uint8_t*)s->deck,word[9],sizeof s->deck))return false;
    for(unsigned i=0;i<3;i++){
        uint32_t seen=0;
        for(unsigned j=0;j<8;j++){
            uint8_t id=s->deck[i][j];
            if(!id || id>QG_CMD_SLEEP || (seen&(1U<<id)))return false;
            seen|=1U<<id;
        }
        qg_deck_migrate(i,s->deck[i]);
    }
    if(n&QG_LOCKED){s->flags=QG_LOCKED;s->volume=255;return true;}
    s->flags=(uint32_t)n;
    s->profile=(uint8_t)profile;s->volume=(uint8_t)volume;
    s->pos=(uint32_t)pos;s->dur=(uint32_t)dur;
    if(!qg_wire_text(word[10],s->title,sizeof s->title) ||
       !qg_wire_text(word[11],s->artist,sizeof s->artist) ||
       ((n&QG_NOTIFY)&&!qg_wire_text(word[12],s->notice,sizeof s->notice)))return false;
    if(n&QG_CLIPS)
        for(unsigned i=0;i<3;i++)
            if(!qg_wire_text(word[13+i],s->clip[i],sizeof s->clip[i]))return false;
    return true;
}

static bool qg_control_arg(const qg_link_state_t *s,uint8_t id,uint32_t *arg,uint64_t generation)
{
    if(s->flags&QG_LOCKED)return false;
#ifdef QG_PULSE_TEST
    if(s->flags&QG_BENCH)return !*arg && id==((s->flags&QG_BENCH_PING)?QG_CMD_PING:QG_CMD_PROBE);
#endif
    if(!(s->flags&QG_CONTROL) || id<QG_CMD_BUILD || id>QG_CMD_CLEAR)return false;
    switch(id){
    case QG_CMD_VOLUME:return *arg<=100;
    case QG_CMD_SEEK:return s->dur && *arg<=s->dur;
    case QG_CMD_CLIP:case QG_CMD_PIN:case QG_CMD_CLEAR:
        if(!(s->flags&QG_CLIPS) || *arg>2 ||
           (id==QG_CMD_CLEAR ? *arg!=0 : !s->clip[*arg][0]))return false;
        *arg+=(uint32_t)(generation%10000000)*10;
        return true;
    default:return !*arg;
    }
}
