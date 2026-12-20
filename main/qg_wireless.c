// One HTTPD task owns the session and all file I/O. The LVGL task publishes
// snapshots and applies each completed catalog change before the next request.
#include "qg_wireless.h"
#include "qg_transfer.h"
#include "qg_deploy.h"
#include "qg_media.h"
#include "qg_services.h"
#include "board.h"
#include "esp_app_desc.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

#define BASE QG_TF_BASE

#define HANDOFF 600
enum { IDLE,BEGIN,END };
static EXT_RAM_BSS_ATTR struct {
    qg_catalog_t installed,available;
    system_info_t info;
    qg_package_t pack;
    bool accepted,storage,changed,action,install,media;
} bridge;
static unsigned phase,code;
static bool locked,active,hotspot,setup;
static char address[24],token[33];
static uint32_t expires;
static int attempts;
extern const uint8_t web_start[] asm("_binary_manager_html_start");
extern const uint8_t web_end[] asm("_binary_manager_html_end");
static uint32_t seconds(void){return esp_timer_get_time()/1000000;}
static unsigned remaining(void)
{
    int32_t left=(int32_t)(expires-seconds());
    return left>0?(unsigned)left:0;
}
bool qg_wire_live(void){return __atomic_load_n(&active,__ATOMIC_ACQUIRE) && remaining();}
bool qg_transfer_active(void){return qg_wire_live();}
bool qg_wire_locked(void){return locked;}
unsigned qg_wire_pin(void){return __atomic_load_n(&code,__ATOMIC_ACQUIRE);}
bool qg_wire_setup_requested(void){return __atomic_exchange_n(&setup,false,__ATOMIC_ACQ_REL);}
void qg_wire_stop(void)
{
    __atomic_store_n(&active,false,__ATOMIC_RELEASE);
    __atomic_store_n(&code,0,__ATOMIC_RELEASE);
}
static void next_pin(void)
{
    memset(token,0,sizeof token);
    unsigned pin=hotspot?0:100000+esp_random()%900000;
    __atomic_store_n(&code,pin,__ATOMIC_RELEASE);
}
static void sync_ui(unsigned request)
{
    __atomic_store_n(&phase,request,__ATOMIC_RELEASE);
    while(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)!=IDLE)vTaskDelay(pdMS_TO_TICKS(5));
}
void qg_wire_tick(system_info_t *info,qg_catalog_t *index,bool writable)
{
    unsigned p=__atomic_load_n(&phase,__ATOMIC_ACQUIRE);
    if(p==IDLE)return;
    if(p==BEGIN){
        bridge.accepted=ui_wire_page() && qg_wire_live() && info->sd_checked && !qg_services_sd_busy();
        if(bridge.accepted){
            locked=true;
            bridge.info=*info;
            bridge.storage=writable && info->sd_ok && board_sd_ready();
            bridge.installed=qg_installed;bridge.available=qg_available;
            bridge.changed=bridge.action=bridge.media=false;
        }
    }else if(locked){
        if(bridge.changed){
            *index=bridge.available;qg_available=bridge.available;
            if(bridge.action)ui_wire_apply(bridge.pack.id,&bridge.pack,bridge.install);
        }
        info->sd_total=bridge.info.sd_total;info->sd_free=bridge.info.sd_free;
        if(bridge.media)qg_media_rescan();
        locked=false;
    }
    __atomic_store_n(&phase,IDLE,__ATOMIC_RELEASE);
}

static esp_err_t reply(httpd_req_t *r,const char *data)
{
    httpd_resp_set_type(r,"application/json; charset=utf-8");
    return httpd_resp_sendstr(r,data);
}
static esp_err_t error(httpd_req_t *r,const char *status,const char *msg)
{
    char body[256];
    snprintf(body,sizeof body,"{\"error\":\"%s\"}",msg);
    httpd_resp_set_status(r,status);
    httpd_resp_set_hdr(r,"Connection","close");
    reply(r,body);
    return ESP_FAIL;
}
static esp_err_t bad(httpd_req_t *r,const char *msg){return error(r,"400 Bad Request",msg);}
static esp_err_t conflict(httpd_req_t *r,const char *msg){return error(r,"409 Conflict",msg);}
static esp_err_t json(httpd_req_t *r,cJSON *obj)
{
    char *data=cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if(!data)return httpd_resp_send_500(r);
    esp_err_t rv=reply(r,data);
    cJSON_free(data);
    return rv;
}
static bool body(httpd_req_t *r,char *dst,size_t cap)
{
    if(!r->content_len || r->content_len>=cap)return false;
    size_t n=0;
    int64_t deadline=esp_timer_get_time()+6000000;
    while(n<r->content_len){
        int k=httpd_req_recv(r,dst+n,r->content_len-n);
        if(k<=0 || esp_timer_get_time()>=deadline || !qg_wire_live())return false;
        n+=k;
    }
    dst[n]=0;
    return strlen(dst)==n;
}
static bool header(httpd_req_t *r,const char *name,const char *expected)
{
    char val[64];
    return httpd_req_get_hdr_value_str(r,name,val,sizeof val)==ESP_OK && !strcmp(val,expected);
}
static bool allowed_host(httpd_req_t *r)
{
    char port[32];
    snprintf(port,sizeof port,"%s:80",address);
    return header(r,"Host",address) || header(r,"Host",port);
}
static esp_err_t pair(httpd_req_t *r)
{
    char input[16],pin[12];
    if(hotspot)strcpy(pin,"ap");
    else snprintf(pin,sizeof pin,"%06u",qg_wire_pin());
    if(!hotspot && !qg_wire_pin())return conflict(r,"设备已配对，请在设备上重新开启管理");
    if(!body(r,input,sizeof input) || strcmp(input,pin)){
        if(++attempts>=5)qg_wire_stop();
        return error(r,"401 Unauthorized",attempts>=5?"尝试次数过多，请重新开启":"配对码不正确");
    }
    uint8_t bytes[16];esp_fill_random(bytes,sizeof bytes);
    for(int i=0;i<16;i++)snprintf(token+i*2,3,"%02x",bytes[i]);
    __atomic_store_n(&code,0,__ATOMIC_RELEASE);
    attempts=0;
    char data[64];snprintf(data,sizeof data,"{\"token\":\"%s\"}",token);
    return reply(r,data);
}
static uint32_t version(const qg_package_t *p)
{
    uint32_t n=0;
    if(p->route==QG_NATIVE_ROUTE)memcpy(&n,p->native.version,sizeof n);
    return n;
}
static esp_err_t overview(httpd_req_t *r)
{
    cJSON *obj=cJSON_CreateObject();
    cJSON *apps=obj?cJSON_AddArrayToObject(obj,"apps"):NULL;
    if(!apps){cJSON_Delete(obj);return httpd_resp_send_500(r);}
    cJSON_AddStringToObject(obj,"version",esp_app_get_description()->version);
    cJSON_AddStringToObject(obj,"mode",hotspot?"ap":"lan");
    cJSON_AddBoolToObject(obj,"wifi",!hotspot);
    cJSON_AddBoolToObject(obj,"sd",bridge.info.sd_ok);
    cJSON_AddNumberToObject(obj,"total",bridge.info.sd_total);
    cJSON_AddNumberToObject(obj,"free",bridge.info.sd_free);
    cJSON_AddNumberToObject(obj,"battery",bridge.info.battery);
    cJSON_AddBoolToObject(obj,"charging",bridge.info.charging);
    cJSON_AddNumberToObject(obj,"left",remaining());
    for(int i=1;i<=SHELL_MAX_APPS;i++){
        uint32_t bit=QG_APP_BIT(i);
        bool installed=(bridge.installed.mask&bit)!=0;
        bool available=(bridge.available.mask&bit)!=0;
        if(!installed && !available)continue;
        const qg_package_t *p=installed?&bridge.installed.item[i]:&bridge.available.item[i];
        cJSON *app=cJSON_CreateObject();
        if(!app || !cJSON_AddItemToArray(apps,app)){
            cJSON_Delete(app);cJSON_Delete(obj);return httpd_resp_send_500(r);
        }
        bool native=p->route==QG_NATIVE_ROUTE;
        bool match=bridge.storage && available && native && !memcmp(p,&bridge.available.item[i],sizeof *p);
        uint32_t pending=match && installed?qg_deploy_pending(BASE,i,p):0;
        cJSON_AddNumberToObject(app,"id",i);
        cJSON_AddBoolToObject(app,"installed",installed);
        cJSON_AddStringToObject(app,"kind",native?"native":p->route==QG_CARD_ROUTE?"card":"builtin");
        cJSON_AddStringToObject(app,"name",p->name[0]?p->name:shell_name(i));
        cJSON_AddStringToObject(app,"description",p->description);
        cJSON_AddNumberToObject(app,"version",version(p));
        cJSON_AddNumberToObject(app,"update",pending);
        cJSON_AddBoolToObject(app,"canInstall",match&&!installed);
        cJSON_AddBoolToObject(app,"canRemove",match&&installed);
    }
    return json(r,obj);
}
static esp_err_t upload(httpd_req_t *r)
{
    if(r->content_len<105 || r->content_len>131240)return bad(r,"请选择有效的独立应用安装包");
    char tmp[80];
    snprintf(tmp,sizeof tmp,BASE "/QGApps/V1/w%08lx.tmp",(unsigned long)esp_random());
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0)return conflict(r,"临时文件不可用，请检查存储卡");
    char *buf=malloc(4096);
    size_t done=0;
    uint32_t start=seconds();
    while(buf && done<r->content_len && qg_wire_live() && seconds()-start<45){
        size_t need=r->content_len-done;
        int got=httpd_req_recv(r,buf,need<4096?need:4096);
        if(got<=0 || write(fd,buf,got)!=got)break;
        done+=got;
    }
    free(buf);
    bool complete=done==r->content_len && !fsync(fd);
    if(close(fd))complete=false;
    bool update=false;
    const char *err=complete && qg_wire_live()?
        qg_deploy_upload(BASE,tmp,&bridge.installed,&bridge.pack,&update):"上传中断，请重试";
    unlink(tmp);
    if(err)return bad(r,err);
    bridge.changed=true;
    char data[124];
    snprintf(data,sizeof data,"{\"ok\":true,\"id\":%u,\"version\":%lu,\"update\":%s}",
             bridge.pack.id,(unsigned long)version(&bridge.pack),update?"true":"false");
    return reply(r,data);
}
static esp_err_t action(httpd_req_t *r)
{
    char data[160];
    if(!body(r,data,sizeof data))return bad(r,"无效的管理请求");
    cJSON *obj=cJSON_ParseWithOpts(data,NULL,true);
    const cJSON *i=cJSON_GetObjectItemCaseSensitive(obj,"id");
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(obj,"version");
    const cJSON *op=cJSON_GetObjectItemCaseSensitive(obj,"action");
    const char *err="无效的应用编号或版本";
    if(cJSON_IsNumber(i) && i->valuedouble==i->valueint && i->valueint>=10 && i->valueint<=31 &&
       cJSON_IsNumber(v) && v->valuedouble>=1 && v->valuedouble<=UINT32_MAX &&
       v->valuedouble==(uint32_t)v->valuedouble && cJSON_IsString(op)){
        err=qg_deploy_action(BASE,op->valuestring,i->valueint,(uint32_t)v->valuedouble,
                             &bridge.installed,qg_wire_commit,&bridge.pack);
        if(!err){
            bridge.install=strcmp(op->valuestring,"uninstall")!=0;
            bridge.action=bridge.changed=true;
        }
    }
    cJSON_Delete(obj);
    return err?conflict(r,err):reply(r,"{\"ok\":true}");
}
static esp_err_t route(httpd_req_t *r)
{
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    httpd_resp_set_hdr(r,"X-Content-Type-Options","nosniff");
    httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
    httpd_resp_set_hdr(r,"Referrer-Policy","no-referrer");
    if(!allowed_host(r) || !qg_wire_live())return error(r,"403 Forbidden","无线管理未开启");
    const char *path=r->user_ctx;
    if(!strcmp(path,"/manage") || !strcmp(path,"/")){
        httpd_resp_set_hdr(r,"Content-Security-Policy","default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src 'self' data: blob:; frame-ancestors 'none'; base-uri 'none'");
        httpd_resp_set_type(r,"text/html; charset=utf-8");
        return httpd_resp_send(r,(const char*)web_start,web_end-web_start);
    }
    if(!header(r,"X-QG","1"))return error(r,"403 Forbidden","请求来源无效");
    if(!strcmp(path,"/m/pair"))return pair(r);
    if(!token[0] || !header(r,"X-QG-Token",token))return error(r,"401 Unauthorized","请重新配对");
    if(!strcmp(path,"/m/logout") || !strcmp(path,"/m/setup")){
        char input[4];
        if(!body(r,input,sizeof input) || strcmp(input,"1"))return bad(r,"请确认操作");
        bool switch_wifi=!strcmp(path,"/m/setup");
        esp_err_t rv=reply(r,"{\"ok\":true}");
        if(switch_wifi && !hotspot && rv==ESP_OK)__atomic_store_n(&setup,true,__ATOMIC_RELEASE);
        next_pin();
        return rv;
    }
    sync_ui(BEGIN);
    if(!bridge.accepted)return conflict(r,"设备忙或已退出管理，请重试");
    esp_err_t rv;
    if(!strcmp(path,"/m/state"))rv=overview(r);
    else if(!bridge.storage)rv=conflict(r,"请先挂载可写的 TF 卡");
    else if(!strcmp(path,"/m/upload"))rv=upload(r);
    else if(!strcmp(path,"/m/action"))rv=action(r);
    else if(!strcmp(path,"/m/files"))rv=qg_transfer_list(r);
    else if(!strcmp(path,"/m/put"))rv=qg_transfer_upload(r,&bridge.media);
    else if(!strcmp(path,"/m/mkdir"))rv=qg_transfer_mkdir(r);
    else rv=qg_transfer_download(r);
    if(bridge.changed)qg_catalog_scan(BASE,&bridge.available);
    if(bridge.changed || (rv==ESP_OK && (!strcmp(path,"/m/put") || !strcmp(path,"/m/mkdir"))))esp_vfs_fat_info(BASE,&bridge.info.sd_total,&bridge.info.sd_free);
    sync_ui(END);
    return rv;
}
bool qg_wire_serve(httpd_handle_t hd,const char *ip,bool ap)
{
    static const char *const urls[]={"/m/pair","/m/state","/m/upload","/m/action",
        "/m/files","/m/get","/m/put","/m/mkdir","/m/logout","/m/setup","/manage","/"};
    static const httpd_method_t methods[]={HTTP_POST,HTTP_GET,HTTP_POST,HTTP_POST,
        HTTP_GET,HTTP_GET,HTTP_POST,HTTP_POST,HTTP_POST,HTTP_POST,HTTP_GET,HTTP_GET};
    hotspot=ap;
    snprintf(address,sizeof address,"%s",ip);
    attempts=0;
    __atomic_store_n(&setup,false,__ATOMIC_RELEASE);
    next_pin();
    expires=seconds()+HANDOFF;
    for(unsigned i=0;i<(sizeof urls/sizeof urls[0])-(ap?1:0);i++){
        httpd_uri_t u={.uri=urls[i],.method=methods[i],.handler=route,.user_ctx=(void*)urls[i]};
        if(httpd_register_uri_handler(hd,&u)!=ESP_OK)return false;
    }
    __atomic_store_n(&active,true,__ATOMIC_RELEASE);
    return true;
}
