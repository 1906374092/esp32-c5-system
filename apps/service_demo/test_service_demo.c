// Host-only fake services. No actual network, storage or signing key needed.
#include "qg_sdk.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int request, reject, views;
static const char marker[] = "qg-service-demo-v1";
static char result[32];
static union { max_align_t align; unsigned char bytes[QG_STATE_BYTES]; } state;
static qg_services_t services;
static qg_sdk_t api;

static int queue(int op)
{
    assert(!request);
    if (reject) return reject;
    request = op;
    return QG_OK;
}
static int http(const char *url)
{
    assert(!strcmp(url, "https://api.open-meteo.com/v1/forecast?latitude=52.52&longitude=13.41&current=temperature_2m"));
    return queue(QG_HTTPS_GET);
}
static int read_key(const char *k)
{
    assert(!strcmp(k,"demo_probe_v1"));
    return queue(QG_GET);
}
static int save_key(const char *k, const void *buf, uint32_t size)
{
    assert(!strcmp(k,"demo_probe_v1") && size==sizeof marker-1 && !memcmp(buf,marker,size));
    return queue(QG_PUT);
}
static int erase_key(const char *k)
{
    assert(!strcmp(k,"demo_probe_v1"));
    return queue(QG_REMOVE);
}
static void box(int x,int y,int w,int h,int radius,uint32_t color)
{
    (void)radius; (void)color;
    assert(x>=0 && y>=0 && w>0 && h>0 && x+w<=api.width && y+h<=api.height);
    ++views;
}
static void text(int x,int y,int w,int px,int align,uint32_t rgb,const char *s)
{
    assert(s && strlen(s)<256);
    box(x,y,w,px+6,align,rgb);
}
static void button(int x,int y,int w,int h,int r,int key,uint32_t bg,uint32_t fg,int px,const char *s)
{
    (void)fg; (void)px;
    box(x,y,w,h,r,bg);
    assert(s && h>=44 && (key==-1 || (key>0 && key<=3)));
    if (api.width==480 && key>0) {
        int tx = key==1?420:key==2?124:356, ty=key==1?30:240;
        assert(x<=tx && tx<x+w && y<=ty && ty<y+h);
    }
}
static void record(const char *s) { snprintf(result,sizeof result,"%s",s); }
static void action(int n,const char *expected)
{
    api.action=n;
    views=0;
    result[0]='\0';
    qg_app(&api);
    assert(views>0 && views<48 && !strcmp(result,expected));
}
static void event(int op,int status,int code,const char *data,const char *expected)
{
    assert(request==op);
    request=0;
    services.event=(qg_service_event_t){op,status,code,data?(uint32_t)strlen(data):0,data};
    action(QG_ACTION_SERVICE,expected);
    services.event=(qg_service_event_t){0};
}
static void roundtrip(int land)
{
    memset(&state,0,sizeof state);
    services=(qg_services_t){
        .version=QG_SERVICES_VERSION, .https_get=http, .get=read_key, .put=save_key, .remove=erase_key,
        .info={.landscape=land,.heap_free=73000,.psram_free=8100000,.wifi=1,.sd=1,.rtc_valid=1}
    };
    api=(qg_sdk_t){.abi=QG_ABI,.width=land?480:320,.height=land?276:436,
                   .state=state.bytes,.box=box,.text=text,.button=button,.format=snprintf,.result=record};
    action(0,"UNSUPPORTED");
    api.services=&services;
    action(0,"READY");
    action(1,"INFO_OK");
    reject=QG_ERR_OFFLINE;
    action(2,"HTTP_ERROR");
    reject=0;
    action(2,"BUSY");
    action(3,"BUSY");
    action(0,"BUSY");
    event(QG_HTTPS_GET,QG_OK,200,"{\"temperature_2m\":12}","HTTP_OK");
    action(2,"BUSY");
    event(QG_HTTPS_GET,QG_OK,200,"{}","HTTP_ERROR");
    action(2,"BUSY");
    event(QG_HTTPS_GET,QG_ERR_HTTP,404,NULL,"HTTP_ERROR");
    action(3,"BUSY");
    event(QG_GET,QG_OK,0,"unrelated data","TF_ERROR");
    assert(!request);
    action(3,"BUSY");
    event(QG_GET,QG_ERR_NOT_FOUND,0,NULL,"BUSY");
    event(QG_PUT,QG_OK,0,NULL,"BUSY");
    event(QG_GET,QG_OK,0,marker,"BUSY");
    event(QG_REMOVE,QG_OK,0,NULL,"BUSY");
    event(QG_GET,QG_ERR_NOT_FOUND,0,NULL,"TF_OK");
    action(3,"BUSY");
    event(QG_GET,QG_OK,0,marker,"BUSY");
    event(QG_REMOVE,QG_OK,0,NULL,"BUSY");
    event(QG_GET,QG_ERR_NOT_FOUND,0,NULL,"BUSY");
    event(QG_PUT,QG_OK,0,NULL,"BUSY");
    event(QG_GET,QG_OK,0,"changed","TF_ERROR");
    assert(!request);
    action(3,"BUSY");
    request=0;
    services.session++;
    action(0,"READY");
    action(1,"INFO_OK");
}
int main(void)
{
    roundtrip(1); roundtrip(0);
    puts("PASS: both layouts, info, HTTPS status and response, TF transaction, collision and resume");
    return 0;
}
