// Exercise the firmware parser without opening a socket.
#include "qg_portal_dns.h"
#include <assert.h>
#include <stdio.h>

static const uint8_t query[]={
    0x45,0x67,1,0,0,1,0,0,0,0,0,0,
    7,'c','a','p','t','i','v','e',5,'a','p','p','l','e',3,'c','o','m',0,0,1,0,1
};
static const uint8_t answer[]={0xc0,12,0,1,0,1,0,0,0,0,0,4,192,168,4,1};
static const uint8_t opt[]={0,0,41,4,208,0,0,0x80,0,0,4,0,12,0,0};

int main(void)
{
    uint8_t p[512];
    const size_t n=sizeof query;
    memcpy(p,query,n);
    assert(portal_dns_reply(p,n,sizeof p)==n+sizeof answer);
    assert(p[0]==0x45 && p[1]==0x67 && p[2]==0x85 && !p[3] && p[7]==1);
    assert(!memcmp(p+12,query+12,n-12) && !memcmp(p+n,answer,sizeof answer));
    assert(!portal_dns_reply(p,n+sizeof answer,sizeof p)); // Never answer a reply.

    memcpy(p,query,n);
    p[11]=1;
    memcpy(p+n,opt,sizeof opt);
    for(size_t i=n;i<n+sizeof opt;i++) assert(!portal_dns_reply(p,i,sizeof p));
    assert(portal_dns_reply(p,n+sizeof opt,sizeof p)==n+sizeof answer);
    assert(!p[11] && !memcmp(p+n,answer,sizeof answer));
    for(int type=28;type<=65;type+=37){ // AAAA and HTTPS
        memcpy(p,query,n);
        p[n-3]=type;
        assert(portal_dns_reply(p,n,sizeof p)==n && !p[7] && p[n-3]==type);
    }

    memcpy(p,query,n);
    for(size_t i=0;i<n;i++) assert(!portal_dns_reply(p,i,sizeof p));
    assert(!portal_dns_reply(p,n,n+sizeof answer-1));
    assert(!portal_dns_reply(p,n+1,sizeof p));
    const uint8_t bad[][2]={{2,0x80},{2,0x08},{2,2},{5,2},{7,1},{11,2},
                            {12,64},{12,0xc0},{20,63},{sizeof query-1,3}};
    for(size_t i=0;i<sizeof bad/sizeof bad[0];i++){
        memcpy(p,query,n);
        p[bad[i][0]]=bad[i][1];
        assert(!portal_dns_reply(p,n,sizeof p));
    }
    // Maximal 255-byte QNAME and one byte too many.
    for(size_t extra=0;extra<=1;extra++){
        memcpy(p,query,12);
        size_t pos=12;
        for(int i=0;i<4;i++){
            size_t len=i==3?61+extra:63;
            p[pos++]=(uint8_t)len;
            memset(p+pos,'a',len);
            pos+=len;
        }
        memcpy(p+pos,query+n-5,5);
        assert(portal_dns_reply(p,pos+5,sizeof p)==(extra?0:pos+5+sizeof answer));
    }
    puts("Portal DNS tests passed");
}
