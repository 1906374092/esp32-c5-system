// Diagnostic firmware only. Run outside the UI and HTTP server tasks.
// Exercise the real management endpoints over lwIP. Never log a request body,
// URL, credentials or a response body, including when a check fails.
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern const uint8_t wp_v1[] asm("_binary_demo_v1_qapp_start");
extern const uint8_t wp_v1_end[] asm("_binary_demo_v1_qapp_end");
extern const uint8_t wp_v2[] asm("_binary_demo_v2_qapp_start");
extern const uint8_t wp_v2_end[] asm("_binary_demo_v2_qapp_end");

typedef struct {
    const char *ip;
    char token[33];
    size_t used;
    bool overflow;
    char reply[16*1024];
    uint8_t bytes[4099];
} wire_probe_t;

static esp_err_t wp_event(esp_http_client_event_t *e)
{
    if(e->event_id!=HTTP_EVENT_ON_DATA || e->data_len<=0)return ESP_OK;
    wire_probe_t *w=e->user_data;
    if((size_t)e->data_len>=sizeof w->reply-w->used){
        w->overflow=true;
        return ESP_FAIL;
    }
    memcpy(w->reply+w->used,e->data,e->data_len);
    w->used+=e->data_len;
    return ESP_OK;
}

static bool wp_request(wire_probe_t *w,const char *path,const char *type,
                       const void *data,size_t n)
{
    char url[144];
    int len=snprintf(url,sizeof url,"http://%s%s",w->ip,path);
    if(len<0 || len>=sizeof url)return false;
    w->used=0;
    w->overflow=false;
    esp_http_client_config_t config={
        .url=url,.timeout_ms=12000,.disable_auto_redirect=true,
        .method=data?HTTP_METHOD_POST:HTTP_METHOD_GET,
        .event_handler=wp_event,.user_data=w
    };
    esp_http_client_handle_t client=esp_http_client_init(&config);
    if(!client)return false;
    esp_err_t rc=esp_http_client_set_header(client,"X-QG","1");
    if(rc==ESP_OK && w->token[0])
        rc=esp_http_client_set_header(client,"X-QG-Token",w->token);
    if(rc==ESP_OK && data)rc=esp_http_client_set_header(client,"Content-Type",type);
    if(rc==ESP_OK && data)rc=esp_http_client_set_post_field(client,data,n);
    if(rc==ESP_OK)rc=esp_http_client_perform(client);
    int status=esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    w->reply[w->used]=0;
    bool ok=rc==ESP_OK && status==200 && !w->overflow;
    if(!ok)ESP_LOGI("qg_wiretest","http=%d rc=%d overflow=%d",status,(int)rc,w->overflow);
    return ok;
}

static cJSON *wp_json(wire_probe_t *w,const char *path,const char *type,const void *data,size_t n)
{
    if(!wp_request(w,path,type,data,n) || memchr(w->reply,0,w->used))return NULL;
    return cJSON_ParseWithOpts(w->reply,NULL,true);
}

static bool wp_pair(wire_probe_t *w,unsigned pin)
{
    char input[12]="ap";
    if(pin)snprintf(input,sizeof input,"%06u",pin);
    cJSON *json=wp_json(w,"/m/pair","text/plain",input,strlen(input));
    const char *value=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json,"token"));
    bool ok=value && strlen(value)==32 && strspn(value,"0123456789abcdef")==32;
    if(ok)memcpy(w->token,value,sizeof w->token);
    cJSON_Delete(json);
    return ok;
}

static bool wp_absent(const char *path)
{
    struct stat st;
    return stat(path,&st)<0 && errno==ENOENT;
}

static bool wp_slot_free(void)
{
    // An invalid/conflicting package may have been omitted from /m/state.
    static const char *const suffix[]={"qapp","qga","qnext","qbak","qprev"};
    for(size_t i=0;i<sizeof suffix/sizeof *suffix;i++){
        char path[64];
        snprintf(path,sizeof path,"/sdcard/QGApps/V1/12.%s",suffix[i]);
        if(!wp_absent(path))return false;
    }
    return true;
}

static bool wp_flag(const cJSON *item,bool value)
{
    return value?cJSON_IsTrue(item):cJSON_IsFalse(item);
}

static bool wp_state(wire_probe_t *w,int version,bool installed,int pending)
{
    cJSON *json=wp_json(w,"/m/state",NULL,NULL,0);
    cJSON *apps=cJSON_GetObjectItemCaseSensitive(json,"apps");
    bool ok=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"sd")) && cJSON_IsArray(apps);
    uint32_t seen=0;
    cJSON *app;
    cJSON_ArrayForEach(app,apps){
        cJSON *id=cJSON_GetObjectItemCaseSensitive(app,"id");
        if(!cJSON_IsNumber(id) || id->valueint<1 || id->valueint>31 ||
           id->valuedouble!=id->valueint || (seen&(UINT32_C(1)<<id->valueint))){
            ok=false;
            break;
        }
        seen|=UINT32_C(1)<<id->valueint;
        if(id->valueint!=12)continue;
        const char *kind=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(app,"kind"));
        ok=ok && kind && !strcmp(kind,"native") &&
            cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(app,"version"))==version &&
            cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(app,"update"))==pending &&
            wp_flag(cJSON_GetObjectItemCaseSensitive(app,"installed"),installed) &&
            wp_flag(cJSON_GetObjectItemCaseSensitive(app,"canInstall"),!installed) &&
            wp_flag(cJSON_GetObjectItemCaseSensitive(app,"canRemove"),installed);
    }
    cJSON_Delete(json);
    return ok && (seen&(1u<<6)) && (version?(seen&(1u<<12)):(!(seen&(1u<<12)) && wp_slot_free()));
}

static bool wp_ok(const cJSON *json)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"ok"));
}

static bool wp_upload(wire_probe_t *w,int version)
{
    const uint8_t *pkg=version==1?wp_v1:wp_v2;
    size_t n=version==1?(size_t)(wp_v1_end-wp_v1):(size_t)(wp_v2_end-wp_v2);
    // A misconfigured embedded fixture must not touch any other app slot.
    uint32_t v;
    if(n<104 || memcmp(pkg,"QAP1",4) || pkg[5]!=12)return false;
    memcpy(&v,pkg+8,sizeof v);
    if(v!=(uint32_t)version)return false;
    cJSON *json=wp_json(w,"/m/upload","application/octet-stream",pkg,n);
    bool ok=wp_ok(json) && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(json,"id"))==12 &&
        cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(json,"version"))==version &&
        wp_flag(cJSON_GetObjectItemCaseSensitive(json,"update"),version==2);
    cJSON_Delete(json);
    return ok && wp_state(w,1,version==2,version==2?2:0);
}

static bool wp_action(wire_probe_t *w,const char *action,int version)
{
    char input[80];
    snprintf(input,sizeof input,"{\"action\":\"%s\",\"id\":12,\"version\":%d}",action,version);
    cJSON *json=wp_json(w,"/m/action","application/json",input,strlen(input));
    bool ok=wp_ok(json);
    cJSON_Delete(json);
    return ok && wp_state(w,version,strcmp(action,"uninstall")!=0,0);
}

static bool wp_files(wire_probe_t *w)
{
    char name[40],path[80],url[88];
    snprintf(name,sizeof name,"wire-%08x%08x.bin",(unsigned)esp_random(),(unsigned)esp_random());
    snprintf(path,sizeof path,"/sdcard/QGTransfer/%s",name);
    if(!wp_absent(path))return false;
    esp_fill_random(w->bytes,sizeof w->bytes);
    w->bytes[0]=0;
    snprintf(url,sizeof url,"/m/put?dir=inbox&name=%s",name);
    cJSON *json=wp_json(w,url,"application/octet-stream",w->bytes,sizeof w->bytes);
    bool ok=wp_ok(json);
    cJSON_Delete(json);
    ESP_LOGI("qg_wiretest","file_upload pass=%d",ok);
    if(!ok)return false;
    snprintf(url,sizeof url,"/m/get?dir=inbox&name=%s",name);
    ok=wp_request(w,url,NULL,NULL,0) && w->used==sizeof w->bytes &&
       !memcmp(w->reply,w->bytes,sizeof w->bytes);
    ESP_LOGI("qg_wiretest","file_download bytes=%u pass=%d",(unsigned)w->used,ok);
    if(!ok)return false;
    // Only remove the exact file this request created, with both HTTP and
    // direct TF reads agreeing. Failed/ambiguous transfers are left alone.
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    size_t count=fread(w->reply,1,sizeof w->bytes+1,f);
    ok=count==sizeof w->bytes && feof(f) && !ferror(f) && !memcmp(w->reply,w->bytes,count);
    return fclose(f)==0 && ok && unlink(path)==0 && wp_absent(path);
}

static bool wp_step(const char *step,bool ok)
{
    ESP_LOGI("qg_wiretest","%s pass=%d",step,ok);
    return ok;
}

static bool wire_probe(const char *ip,unsigned pin)
{
    if(!ip || !ip[0] || pin>999999)return false;
    wire_probe_t *w=heap_caps_calloc(1,sizeof *w,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!w)return wp_step("allocate",false);
    w->ip=ip;
    bool paired=wp_step("pair",wp_pair(w,pin));
    bool files=paired && wp_step("file_roundtrip_cleanup",wp_files(w));
    bool apps=paired && wp_step("slot_12_free",wp_state(w,0,false,0)) &&
        wp_step("upload_v1",wp_upload(w,1)) &&
        wp_step("repeat_v1",wp_upload(w,1)) &&
        wp_step("install_v1",wp_action(w,"install",1)) &&
        wp_step("stage_v2",wp_upload(w,2)) &&
        wp_step("repeat_v2",wp_upload(w,2)) &&
        wp_step("update_v2",wp_action(w,"update",2)) &&
        wp_step("uninstall_v2",wp_action(w,"uninstall",2)) &&
        wp_step("reinstall_v2",wp_action(w,"install",2));
    if(paired && files && apps){
        cJSON *result=wp_json(w,"/m/setup","text/plain","1",1);
        apps=wp_step("setup_request",wp_ok(result));
        cJSON_Delete(result);
    }
    memset(w->token,0,sizeof w->token);
    free(w);
    return wp_step("complete",files && apps);
}
