// Local calendar, Wi-Fi and opt-in forecast. No default NVS partition access.
#include "qg_net_data.h"
#include "qg_wireless.h"
#include "board.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "lwip/sockets.h"
#include "qg_portal_dns.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#define TAG "qg_net"
#define WEATHER_MAX 12288
#define NET_PRIORITY 3
#define PORTAL_WINDOW_MS (10 * 60000LL)
#define FORECAST_INTERVAL (30 * 60000LL)
typedef struct { uint16_t version; int16_t zone; uint8_t enabled; char city[65]; wifi_account_t wifi; } options_t;
typedef enum { POWER, SCAN, RETRY, FORGET, SETUP, CHECK_WIFI, GOT_IP, DISCONNECTED,
               SCAN_DONE, PHONE_JOIN, TIME_SYNC, WEATHER, TOGGLE, WIRE } op_t;
typedef struct { op_t op; uint32_t arg; } req_t;
static SemaphoreHandle_t mu;
static QueueHandle_t commands;
static EXT_RAM_BSS_ATTR qg_net_state_t state;
static options_t opts;
static EXT_RAM_BSS_ATTR calendar_t calendar;
static wifi_account_t pending;
static nvs_handle_t store;
static bool have_store;
static httpd_handle_t server;
static esp_netif_t *sta, *ap;
static bool wifi_ready, started, trying, sntp_ok;
static int64_t portal_end, portal_startup, try_at, connect_deadline, weather_at;
static int retry_delay;
static bool weather_enabled;
static char today[11];
static void take(void) { xSemaphoreTake(mu,portMAX_DELAY); }
static void give(void) { xSemaphoreGive(mu); }
static void changed(void) { state.revision++; }
static int64_t ms(void) { return esp_timer_get_time()/1000; }
static bool send_cmd(op_t op,uint32_t arg)
{
    req_t request={op,arg};
    return commands && xQueueSend(commands,&request,0)==pdTRUE;
}

bool qg_net_snapshot(qg_net_state_t *out)
{
    if(!out || !mu || xSemaphoreTake(mu,0)!=pdTRUE) return false;
    bool different=out->revision!=state.revision;
    if(different) *out=state;
    give();
    return different;
}
void qg_wifi_enable(bool on) { send_cmd(POWER,on); }
void qg_wifi_scan(void) { send_cmd(SCAN,0); }
void qg_wifi_reconnect(void) { send_cmd(RETRY,0); }
void qg_wifi_forget(void) { send_cmd(FORGET,0); }
void qg_portal(bool open) { if(!open)qg_wire_stop();send_cmd(SETUP,open); }
void qg_wireless(bool open) { if(!open)qg_wire_stop();send_cmd(WIRE,open); }
void qg_event_toggle(uint32_t id) { send_cmd(TOGGLE,id); }
void qg_weather_refresh(void) { send_cmd(WEATHER,0); }
void qg_weather_enable(bool enabled)
{
    if(!mu)return;
    take();weather_enabled=enabled;give();
    if(enabled)send_cmd(WEATHER,1);
}

static void problem(const char *message)
{
    take();
    SET_TEXT(state.error,message);
    changed();
    give();
}

static bool load(const char *key,void *value,size_t bytes)
{
    size_t size=bytes;
    return have_store && nvs_get_blob(store,key,value,&size)==ESP_OK && size==bytes;
}
static bool save(const char *key,const void *value,size_t size)
{
    if(have_store && nvs_set_blob(store,key,value,size)==ESP_OK && nvs_commit(store)==ESP_OK) return true;
    SET_TEXT(state.error,"无法保存设置");
    changed();
    return false;
}

static void list_today(void)
{
    calendar_today(&calendar,today,&state);
    changed();
}
static void roll_day(void)
{
    time_t now=time(NULL);
    struct tm tm;
    char day[11]={0};
    if(now>=1577836800 && localtime_r(&now,&tm)) strftime(day,sizeof day,"%Y-%m-%d",&tm);
    take();
    if(strcmp(today,day)){ SET_TEXT(today,day); list_today(); }
    give();
}
static void clock_changed(void)
{
    time_t now=time(NULL);
    struct tm tm;
    if(now<1577836800 || !localtime_r(&now,&tm)) return;
    bool ok=board_rtc_set(&tm)==ESP_OK;
    take();
    state.synced=true;
    if(!ok) SET_TEXT(state.error,"时钟写入失败");
    changed();
    give();
    roll_day();
}
static void sntp_done(struct timeval *tv) { (void)tv; send_cmd(TIME_SYNC,0); }

static bool commit_calendar(const calendar_t *next)
{
    if(!save("agenda1",next,sizeof *next)) return false;
    calendar=*next;
    list_today();
    return true;
}
static void toggle_event(uint32_t id)
{
    take();
    int i=find_event(&calendar,id);
    if(i>=0) {
        calendar.entries[i].done=!calendar.entries[i].done;
        if(!save("agenda1",&calendar,sizeof calendar)) calendar.entries[i].done=!calendar.entries[i].done;
        list_today();
    }
    give();
}

typedef struct { char *body; int len; bool overflow; } response_t;
static esp_err_t http_event(esp_http_client_event_t *event)
{
    response_t *r=event->user_data;
    if(event->event_id==HTTP_EVENT_ON_DATA && event->data_len>0){
        if(event->data_len>WEATHER_MAX-r->len){r->overflow=true;return ESP_FAIL;}
        memcpy(r->body+r->len,event->data,(size_t)event->data_len);
        r->len+=event->data_len;
    }
    return ESP_OK;
}
static cJSON *get_json(const char *url)
{
    response_t result={.body=calloc(1,WEATHER_MAX+1)};
    if(!result.body) return NULL;
    esp_http_client_config_t cfg={
        .url=url,.timeout_ms=9000,.crt_bundle_attach=esp_crt_bundle_attach,
        .disable_auto_redirect=true,.event_handler=http_event,.user_data=&result,
        .buffer_size=2048,
    };
    cJSON *json=NULL;
    esp_http_client_handle_t client=esp_http_client_init(&cfg);
    if(client){
        if(esp_http_client_perform(client)==ESP_OK && esp_http_client_get_status_code(client)==200 &&
           !result.overflow && result.len>0) json=cJSON_Parse(result.body);
        esp_http_client_cleanup(client);
    }
    free(result.body);
    return json;
}
static void forecast_task(void *arg)
{
    (void)arg;
    qg_weather_t result={0};
    take();
    SET_TEXT(result.city,opts.city);
    give();
    char place[193],url[420];
    unsigned used=0;
    const char hex[]="0123456789ABCDEF";
    for(const unsigned char *p=(const unsigned char*)result.city;*p;p++){
        place[used++]='%';place[used++]=hex[*p>>4];place[used++]=hex[*p&15];
    }
    place[used]=0;
    snprintf(url,sizeof url,"https://geocoding-api.open-meteo.com/v1/search?name=%s&count=1&language=zh&format=json",place);
    cJSON *geo=get_json(url),*first=item(geo,"results",0);
    cJSON *lat=JSON_GET(first,"latitude"),*lon=JSON_GET(first,"longitude");
    bool located=number(lat,-90,90)&&number(lon,-180,180);
    if(located){
        snprintf(url,sizeof url,"https://api.open-meteo.com/v1/forecast?latitude=%.5f&longitude=%.5f"
                 "&current=temperature_2m,weather_code&hourly=temperature_2m,weather_code"
                 "&daily=temperature_2m_max,temperature_2m_min,weather_code&timezone=auto&forecast_days=3&forecast_hours=8",
                 lat->valuedouble,lon->valuedouble);
    }
    bool missing=geo && !located;
    cJSON_Delete(geo);
    if(located){
        cJSON *json=get_json(url);
        parse_weather(json,&result);
        cJSON_Delete(json);
    }
    take();
    state.weather.busy=false;
    if(weather_enabled && !strcmp(opts.city,result.city)){
        if(result.valid){
            save("forecast1",&result,sizeof result);
            result.cached=!state.connected;
            state.weather=result;
        }else{
            state.weather.cached=state.weather.valid;
            SET_TEXT(state.weather.error,missing?"未找到城市":"天气更新失败");
        }
    }
    changed();
    give();
    vTaskDelete(NULL);
}
static void start_forecast(bool manual)
{
    take();
    if(!weather_enabled || state.weather.busy){weather_at=ms()+FORECAST_INTERVAL;give();return;}
    weather_at=ms()+FORECAST_INTERVAL;
    if(!opts.city[0]) SET_TEXT(state.weather.error,"请用手机设置城市");
    else if(!state.connected) SET_TEXT(state.weather.error,"网络未连接");
    else if(time(NULL)<1577836800){
        SET_TEXT(state.weather.error,"等待校时");
        weather_at=ms()+30000;
    }else{
        state.weather.busy=true;
        state.weather.error[0]=0;
        if(xTaskCreate(forecast_task,"forecast",8192,NULL,2,NULL)!=pdPASS){
            state.weather.busy=false;
            SET_TEXT(state.weather.error,"内存不足");
        }
    }
    if(manual || state.weather.busy || state.weather.error[0]) changed();
    give();
}

// HTTPD listens on all addresses. Reject non-AP sockets before reading a
// request, including when the station joins a LAN during provisioning.
static esp_err_t ap_client(httpd_handle_t hd,int fd)
{
    (void)hd;
    struct sockaddr_storage addr={0};
    socklen_t len=sizeof addr;
    if(getsockname(fd,(struct sockaddr *)&addr,&len)!=0) return ESP_FAIL;
    uint32_t local;
    if(addr.ss_family==AF_INET) local=((struct sockaddr_in *)&addr)->sin_addr.s_addr;
#if CONFIG_LWIP_IPV6
    else if(addr.ss_family==AF_INET6){
        const struct in6_addr *ip=&((struct sockaddr_in6 *)&addr)->sin6_addr;
        if(!IN6_IS_ADDR_V4MAPPED(ip)) return ESP_FAIL;
        memcpy(&local,ip->s6_addr+12,sizeof local);
    }
#endif
    else return ESP_FAIL;
    struct ifreq iface={0};
    if(local!=inet_addr("192.168.4.1") || esp_netif_get_netif_impl_name(ap,iface.ifr_name)!=ESP_OK ||
       !iface.ifr_name[0] || setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,&iface,sizeof iface)!=0) return ESP_FAIL;
    return ESP_OK;
}
static bool local_request(httpd_req_t *req)
{
    char host[32];
    return httpd_req_get_hdr_value_str(req,"Host",host,sizeof host)==ESP_OK &&
        (!strcmp(host,"192.168.4.1") || !strcmp(host,"192.168.4.1:80"));
}
static esp_err_t respond(httpd_req_t *req,const char *type,const char *body)
{
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    httpd_resp_set_hdr(req,"X-Frame-Options","DENY");
    httpd_resp_set_hdr(req,"X-Content-Type-Options","nosniff");
    httpd_resp_set_type(req,type);
    return httpd_resp_sendstr(req,body);
}
static esp_err_t error_reply(httpd_req_t *req,const char *message)
{
    httpd_resp_set_status(req,"400 Bad Request");
    return respond(req,"text/plain; charset=utf-8",message);
}

static esp_err_t read_state(httpd_req_t *req,bool details)
{
    if(!local_request(req)) return error_reply(req,"请使用设备屏幕上的地址");
    cJSON *root=cJSON_CreateObject();
    if(!root) return httpd_resp_send_500(req);
    cJSON *array=details?cJSON_AddArrayToObject(root,"events"):NULL;
    take();
    bool ok=setup_status(root,&state);
    if(details) ok=ok && array && cJSON_AddStringToObject(root,"ssid",opts.wifi.ssid) &&
        cJSON_AddStringToObject(root,"city",opts.city) && cJSON_AddNumberToObject(root,"zone",opts.zone);
    for(uint32_t i=0;details && i<calendar.count && ok;i++){
        qg_event_t *e=&calendar.entries[i];
        cJSON *obj=cJSON_CreateObject();
        if(!obj || !cJSON_AddItemToArray(array,obj)){cJSON_Delete(obj);ok=false;break;}
        ok=cJSON_AddNumberToObject(obj,"id",e->id) && cJSON_AddStringToObject(obj,"date",e->date) &&
           cJSON_AddStringToObject(obj,"time",e->time) && cJSON_AddStringToObject(obj,"title",e->title) &&
           cJSON_AddBoolToObject(obj,"done",e->done);
    }
    give();
    char *body=ok?cJSON_PrintUnformatted(root):NULL;
    cJSON_Delete(root);
    if(!body) return httpd_resp_send_500(req);
    esp_err_t err=respond(req,"application/json",body);
    cJSON_free(body);
    return err;
}

static esp_err_t api_get(httpd_req_t *req) { return read_state(req,true); }
static esp_err_t status_get(httpd_req_t *req) { return read_state(req,false); }

static const char *edit_event(cJSON *obj,bool removing)
{
    calendar_t *next=malloc(sizeof *next);
    if(!next) return "内存不足";
    take();
    *next=calendar;
    const char *error=calendar_edit(next,obj,removing);
    if(!error && !commit_calendar(next)) error="日程写入失败";
    give();
    free(next);
    return error;
}

static const char *edit_settings(cJSON *obj)
{
    const char *city=json_string(obj,"city");
    cJSON *zone=JSON_GET(obj,"zone"),*epoch=JSON_GET(obj,"now");
    if(!valid_text(city,64,true)||!number(zone,-720,840)||zone->valueint%15||
       zone->valuedouble!=zone->valueint||!number(epoch,1577836800,4102444799.0))
        return "请检查城市、时区和手机时间";
    take();
    options_t next=opts;
    next.zone=zone->valueint;
    SET_TEXT(next.city,city);
    if(!save("config1",&next,sizeof next)){give();return "设置保存失败";}
    if(strcmp(opts.city,city)){
        bool busy=state.weather.busy;
        memset(&state.weather,0,sizeof state.weather);
        state.weather.busy=busy;
        SET_TEXT(state.weather.city,city);
        if(have_store && nvs_erase_key(store,"forecast1")==ESP_OK) nvs_commit(store);
    }
    opts=next;
    changed();
    give();
    set_zone(next.zone);
    struct timeval tv={.tv_sec=(time_t)epoch->valuedouble};
    if(settimeofday(&tv,NULL) || !send_cmd(TIME_SYNC,0)) return "校时失败，请重试";
    return NULL;
}
static const char *stage_wifi(cJSON *obj,bool scan)
{
    take();
    const char *error=NULL;
    if(!state.portal || state.connected) error="热点已结束，请在设备上重新开启";
    else if(state.phase==QG_SETUP_CONNECTING || state.scanning) error="正在扫描或连接，请稍候";
    else if(!scan){
        error=read_wifi(obj,&pending);
        if(!error) error=check_security(nearby(&state,pending.ssid),&pending);
        if(error) memset(&pending,0,sizeof pending);
    }
    if(!error){
        if(!send_cmd(scan?SCAN:CHECK_WIFI,0)){
            memset(&pending,0,sizeof pending);
            error="设备繁忙，请重试";
        }else if(!scan){
            state.phase=QG_SETUP_CONNECTING;
            state.error[0]=0;
            changed();
            ESP_LOGI(TAG,"setup request accepted");
        }
    }
    give();
    return error;
}
static esp_err_t api_post(httpd_req_t *req)
{
    char header[12];
    if(!local_request(req) || httpd_req_get_hdr_value_str(req,"X-QG",header,sizeof header)!=ESP_OK ||
       strcmp(header,"1") || !req->content_len || req->content_len>1536)
        return error_reply(req,"无效请求");
    char *data=calloc(1,req->content_len+1);
    if(!data) return httpd_resp_send_500(req);
    const int64_t deadline=ms()+8000;
    size_t used=0;
    while(used<req->content_len){
        int n=httpd_req_recv(req,data+used,req->content_len-used);
        if(n<=0 || ms()>deadline){free(data);return ESP_FAIL;}
        used+=n;
    }
    cJSON *obj=flat_request(data,used)?cJSON_ParseWithOpts(data,NULL,true):NULL;
    free(data);
    const char *action=json_string(obj,"action");
    const char *error=NULL;
    bool close=false;
    if(!action) error="无效请求";
    else if(!strcmp(action,"settings")) error=edit_settings(obj);
    else if(!strcmp(action,"event")) error=edit_event(obj,false);
    else if(!strcmp(action,"delete")) error=edit_event(obj,true);
    else if(!strcmp(action,"wifi")) error=stage_wifi(obj,false);
    else if(!strcmp(action,"scan")) error=stage_wifi(obj,true);
    else if(!strcmp(action,"close")) close=true;
    else error="不支持的操作";
    cJSON_Delete(obj);
    if(error) return error_reply(req,error);
    esp_err_t sent=respond(req,"application/json","{}");
    if(sent==ESP_OK && close) send_cmd(SETUP,0);
    return sent;
}

#include "phone_page.h"

static esp_err_t portal_redirect(httpd_req_t *req,httpd_err_code_t code)
{
    (void)code;
    if(req->method!=HTTP_GET) return httpd_resp_send_404(req);
    httpd_resp_set_status(req,"303 See Other");
    httpd_resp_set_hdr(req,"Location","http://192.168.4.1/");
    return respond(req,"text/html; charset=utf-8","<a href='http://192.168.4.1/'>打开栖光设置</a>");
}
static esp_err_t serve_page(httpd_req_t *req)
{
    if(!local_request(req)) return portal_redirect(req,HTTPD_404_NOT_FOUND);
    ESP_LOGI(TAG,"setup page opened");
    httpd_resp_set_hdr(req,"Content-Security-Policy","default-src 'self' 'unsafe-inline'; frame-ancestors 'none'");
    return respond(req,"text/html; charset=utf-8",phone_page);
}
// A LAN session is opt-in. Only accept IPv4 connections on the current station
// address and subnet. The AP-only provisioning handlers never run on this listener.
static esp_err_t station_client(httpd_handle_t hd,int fd)
{
    (void)hd;
    struct sockaddr_storage a={0},b={0};
    socklen_t n=sizeof a,m=sizeof b;
    esp_netif_ip_info_t ip;
    if(getsockname(fd,(struct sockaddr *)&a,&n) || getpeername(fd,(struct sockaddr *)&b,&m) ||
       esp_netif_get_ip_info(sta,&ip)!=ESP_OK || !ip.ip.addr || !ip.netmask.addr)return ESP_FAIL;
    uint32_t local,peer;
    if(a.ss_family==AF_INET && b.ss_family==AF_INET){
        local=((struct sockaddr_in*)&a)->sin_addr.s_addr;
        peer=((struct sockaddr_in*)&b)->sin_addr.s_addr;
    }
#if CONFIG_LWIP_IPV6
    else if(a.ss_family==AF_INET6 && b.ss_family==AF_INET6){
        const struct in6_addr *l=&((struct sockaddr_in6*)&a)->sin6_addr;
        const struct in6_addr *r=&((struct sockaddr_in6*)&b)->sin6_addr;
        if(!IN6_IS_ADDR_V4MAPPED(l)||!IN6_IS_ADDR_V4MAPPED(r))return ESP_FAIL;
        memcpy(&local,l->s6_addr+12,4);memcpy(&peer,r->s6_addr+12,4);
    }
#endif
    else return ESP_FAIL;
    if(local!=ip.ip.addr || ((peer^local)&ip.netmask.addr))return ESP_FAIL;
    struct ifreq iface={0};
    if(esp_netif_get_netif_impl_name(sta,iface.ifr_name)!=ESP_OK ||
       setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,&iface,sizeof iface))return ESP_FAIL;
    return ESP_OK;
}
static bool serve(bool hotspot)
{
    httpd_config_t cfg=HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets=3;
    cfg.open_fn=hotspot?ap_client:station_client;
    cfg.max_uri_handlers=16;
    cfg.max_resp_headers=12;
    cfg.task_priority=3;
    cfg.lru_purge_enable=true;
    cfg.max_req_hdr_len=4608; // includes a percent-encoded TF path, up to 3 * 1023 bytes
    cfg.recv_wait_timeout=3;
    cfg.send_wait_timeout=3;
    cfg.stack_size=11264;
    if(httpd_start(&server,&cfg)!=ESP_OK) return false;
    if(!qg_wire_serve(server,hotspot?"192.168.4.1":state.ip,hotspot))return false;
    if(!hotspot)return true;
    const httpd_uri_t routes[]={
        {.uri="/",.method=HTTP_GET,.handler=serve_page},
        {.uri="/api",.method=HTTP_GET,.handler=api_get},
        {.uri="/status",.method=HTTP_GET,.handler=status_get},
        {.uri="/api",.method=HTTP_POST,.handler=api_post},
    };
    for(size_t i=0;i<sizeof routes/sizeof routes[0];i++)
        if(httpd_register_uri_handler(server,&routes[i])!=ESP_OK) return false;
    return httpd_register_err_handler(server,HTTPD_404_NOT_FOUND,portal_redirect)==ESP_OK;
}

static void net_event(void *ctx,esp_event_base_t base,int32_t event,void *data)
{
    (void)ctx;
    if(base==IP_EVENT && event==IP_EVENT_STA_GOT_IP) send_cmd(GOT_IP,0);
    if(base==IP_EVENT && event==IP_EVENT_AP_STAIPASSIGNED) ESP_LOGI(TAG,"phone DHCP lease issued");
    if(base!=WIFI_EVENT) return;
    if(event==WIFI_EVENT_AP_STACONNECTED || event==WIFI_EVENT_AP_STADISCONNECTED)
        send_cmd(PHONE_JOIN,event==WIFI_EVENT_AP_STACONNECTED);
    if(event==WIFI_EVENT_STA_DISCONNECTED){
        wifi_event_sta_disconnected_t *why=data;
        send_cmd(DISCONNECTED,why?why->reason:0);
    }else if(event==WIFI_EVENT_SCAN_DONE) send_cmd(SCAN_DONE,0);
}
// The convenience create_default_wifi_* wrappers abort on allocation failure.
// Construct the same interfaces explicitly so a busy device can report an error.
static esp_netif_t *make_interface(bool hotspot)
{
    esp_netif_config_t sta_cfg=ESP_NETIF_DEFAULT_WIFI_STA(),ap_cfg=ESP_NETIF_DEFAULT_WIFI_AP();
    esp_netif_t *iface=esp_netif_new(hotspot?&ap_cfg:&sta_cfg);
    if(!iface) return NULL;
    esp_err_t result=hotspot?esp_netif_attach_wifi_ap(iface):esp_netif_attach_wifi_station(iface);
    if(result==ESP_OK)
        result=hotspot?esp_wifi_set_default_wifi_ap_handlers():esp_wifi_set_default_wifi_sta_handlers();
    if(result==ESP_OK) return iface;
    esp_netif_destroy_default_wifi(iface);
    return NULL;
}
static bool ensure_driver(void)
{
    if(wifi_ready) return true;
    if(!sta) sta=make_interface(false);
    if(!ap) ap=make_interface(true);
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable=0;
    if(!sta || !ap || esp_wifi_init(&cfg)!=ESP_OK) return false;
    if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK){
        esp_wifi_deinit();
        return false;
    }
    wifi_ready=true;
    return true;
}
static void stop_portal(void)
{
    portal_end=portal_startup=0;
    qg_wire_stop();
    portal_dns_stop();
    if(server){ httpd_stop(server); server=NULL; }
    take();
    state.wireless=false;state.pair_code=0;
    state.portal=state.phone_joined=false;
    memset(state.ap_ssid,0,sizeof state.ap_ssid);
    memset(state.ap_key,0,sizeof state.ap_key);
    memset(&pending,0,sizeof pending);
    changed();
    give();
}
static void stop_radio(void)
{
    stop_portal();
    if(started){
        if(state.scanning){esp_wifi_scan_stop();esp_wifi_clear_ap_list();}
        esp_wifi_stop();
    }
    started=false;
    trying=false;
    try_at=connect_deadline=0;
    take();
    state.connected=state.connecting=state.scanning=false;
    state.phase=QG_SETUP_READY;
    state.ip[0]=0;
    state.rssi=0;
    state.weather.cached=state.weather.valid;
    SET_TEXT(state.ssid,opts.wifi.ssid);
    changed();
    give();
}
static void later(void)
{
    if(opts.enabled && opts.wifi.ssid[0]){
        try_at=ms()+retry_delay*1000;
        if(retry_delay<60) retry_delay=retry_delay<30?retry_delay*2:60;
    }
}
static void open_portal(void)
{
    stop_radio();
    // Enable the RF entropy source before generating a new per-session WPA2
    // password. No station connection is requested during this step.
    if(!ensure_driver() || esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK || esp_wifi_start()!=ESP_OK) goto fail;
    started=true;
    wifi_config_t config={0};
    uint8_t random[20];
    esp_fill_random(random,sizeof random);
    if(esp_wifi_stop()!=ESP_OK) goto fail;
    started=false;
    if(esp_wifi_set_mode(WIFI_MODE_APSTA)!=ESP_OK) goto fail;
    snprintf((char*)config.ap.ssid,sizeof config.ap.ssid,"QiGuang-%02X%02X%02X",random[0],random[1],random[2]);
    const char alphabet[]="ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    for(int i=0;i<16;i++) config.ap.password[i]=alphabet[random[i+3]&31];
    config.ap.authmode=WIFI_AUTH_WPA2_PSK;
    config.ap.max_connection=1;
    config.ap.channel=1;
    if(esp_wifi_set_config(WIFI_IF_AP,&config)!=ESP_OK || esp_wifi_start()!=ESP_OK) goto fail;
    started=true;
    if(!serve(true)) goto fail;
    portal_end=ms()+PORTAL_WINDOW_MS;
    portal_startup=ms()+250;
    take();
    SET_TEXT(state.ap_ssid,(const char*)config.ap.ssid);
    SET_TEXT(state.ap_key,(const char*)config.ap.password);
    state.portal=true;
    state.scan_count=0;
    state.phase=QG_SETUP_READY;
    state.error[0]=0;
    changed();
    give();
    return;
fail:
    stop_radio();
    take();state.phase=QG_SETUP_FAILED;changed();give();
    problem("无法开启手机设置");
    later();
}
static void setup_failed(qg_setup_phase_t phase,const char *message)
{
    // Keep the same encrypted AP, phone session and previous saved account.
    esp_wifi_disconnect();
    connect_deadline=0;
    trying=false;
    take();
    memset(&pending,0,sizeof pending);
    state.phase=phase;
    state.connecting=false;
    SET_TEXT(state.error,message);
    changed();
    give();
    ESP_LOGI(TAG,"trial failed, setup still available");
}
static void failed(const char *message)
{
    if(trying && state.portal){
        setup_failed(QG_SETUP_FAILED,message);
        return;
    }
    stop_radio();
    problem(message);
    later();
}
static void connect_wifi(bool trial)
{
    if(!trial) stop_radio();
    trying=trial;
    wifi_account_t *account=trial?&pending:&opts.wifi;
    if(!account->ssid[0]){failed("请先用手机配网");return;}
    wifi_config_t config={0};
    memcpy(config.sta.ssid,account->ssid,strlen(account->ssid));
    memcpy(config.sta.password,account->key,strlen(account->key));
    config.sta.threshold.authmode=account->key[0]?WIFI_AUTH_WPA2_PSK:WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable=true;
    config.sta.sae_pwe_h2e=WPA3_SAE_PWE_BOTH;
    // Start on the channel we just measured. This is only a hint; a router
    // that changes channels can still be found without pinning its BSSID.
    const qg_wifi_network_t *known=nearby(&state,account->ssid);
    if(known && known->channel){
        config.sta.channel=known->channel;
        config.sta.scan_method=WIFI_FAST_SCAN;
    }else{
        config.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
        config.sta.failure_retry_cnt=1;
    }
    if(!ensure_driver() || (!trial && esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK) ||
       esp_wifi_set_config(WIFI_IF_STA,&config)!=ESP_OK || (!trial && esp_wifi_start()!=ESP_OK)){
        failed("无线网络启动失败");return;
    }
    started=true;
    esp_err_t rc=esp_wifi_connect();
    if(rc!=ESP_OK){
        ESP_LOGW(TAG,"station start failed: %s",esp_err_to_name(rc));
        failed(rc==ESP_ERR_NO_MEM?"内存不足，请关闭其他应用":"无线网络忙，请稍后重试");
        return;
    }
    connect_deadline=ms()+30000;
    if(trial && portal_end<connect_deadline+30000) portal_end=connect_deadline+30000;
    take();
    state.connecting=true;
    SET_TEXT(state.ssid,account->ssid);
    state.error[0]=0;
    changed();
    give();
}
static void acquired_ip(void)
{
    wifi_ap_record_t record;
    esp_netif_ip_info_t info;
    if(!started || !state.connecting || esp_wifi_sta_get_ap_info(&record)!=ESP_OK ||
       esp_netif_get_ip_info(sta,&info)!=ESP_OK || !info.ip.addr) return;
    const wifi_account_t *target=trying?&pending:&opts.wifi;
    if(strncmp((const char*)record.ssid,target->ssid,sizeof record.ssid)) return;
    take();
    state.error[0]=0;
    if(trying){
        options_t next=opts;
        next.wifi=pending;
        next.enabled=1;
        if(!save("config1",&next,sizeof next)){
            give();
            setup_failed(QG_SETUP_UNSAVED,"网络可用，保存失败，请重试");
            return;
        }
        opts=next;
        state.phase=QG_SETUP_CONNECTED;
        // Allow the phone to read success. Close immediately on subnet overlap.
        uint32_t common=info.netmask.addr & inet_addr("255.255.255.0");
        portal_end=ms()+(((info.ip.addr^inet_addr("192.168.4.1"))&common)?8000:0);
        ESP_LOGI(TAG,"trial DHCP and save succeeded");
        memset(&pending,0,sizeof pending);
        trying=false;
    }
    state.enabled=true;
    state.configured=opts.wifi.ssid[0]!=0;
    state.connected=true;
    state.connecting=false;
    state.rssi=record.rssi;
    snprintf(state.ip,sizeof state.ip,IPSTR,IP2STR(&info.ip));
    changed();
    give();
    connect_deadline=try_at=0;
    retry_delay=3;
    // Keep the DHCP-provided resolvers. Never redirect LAN DNS to another service.
    esp_netif_dns_info_t dns={0};
    if(esp_netif_get_dns_info(sta,ESP_NETIF_DNS_MAIN,&dns)!=ESP_OK ||
       (dns.ip.type==ESP_IPADDR_TYPE_V4 && !dns.ip.u_addr.ip4.addr)) problem("网络未分配 DNS");
    if(sntp_ok && esp_netif_sntp_start()!=ESP_OK) problem("网络校时启动失败");
    weather_at=ms()+1500;
}

static int64_t scan_deadline;
static void scan_wifi(void)
{
    if(state.portal && (state.connected || state.phase==QG_SETUP_CONNECTING)) return;
    if(state.connecting || state.scanning || (!opts.enabled && !state.portal)){
        problem(!opts.enabled?"请先打开 Wi-Fi":"请稍候");
        return;
    }
    if(!started){
        if(!ensure_driver() || esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK || esp_wifi_start()!=ESP_OK){
            problem("无法启动扫描");return;
        }
        started=true;
    }
    wifi_scan_config_t scan={.scan_type=WIFI_SCAN_TYPE_ACTIVE};
    scan.scan_time.active.min=45;
    scan.scan_time.active.max=100;
    // Give passive channels at least a full typical 102.4 ms beacon interval.
    scan.scan_time.passive=165;
    if(esp_wifi_scan_start(&scan,false)!=ESP_OK){problem("扫描失败");return;}
    scan_deadline=ms()+18000;
    take();
    state.scanning=true;
    state.scan_count=0;
    state.error[0]=0;
    if(state.portal) state.phase=QG_SETUP_READY;
    changed();
    give();
}
static qg_wifi_security_t classify_wifi(wifi_auth_mode_t mode)
{
    switch(mode){
    case WIFI_AUTH_OPEN: return QG_WIFI_OPEN;
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK:
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK: return QG_WIFI_PERSONAL;
    case WIFI_AUTH_WPA_ENTERPRISE:
    case WIFI_AUTH_WPA2_ENTERPRISE:
    case WIFI_AUTH_WPA3_ENTERPRISE:
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
    case WIFI_AUTH_WPA3_ENT_192: return QG_WIFI_ENTERPRISE;
    default: return QG_WIFI_UNSUPPORTED;
    }
}
static void scan_done(void)
{
    if(!state.scanning) return;
    uint16_t n=QG_WIFI_MAX*2;
    wifi_ap_record_t *list=calloc(n,sizeof *list);
    bool success=list && esp_wifi_scan_get_ap_records(&n,list)==ESP_OK;
    if(!success){esp_wifi_clear_ap_list();n=0;}
    take();
    state.scanning=false;
    state.scan_count=0;
    for(int i=0;i<n && state.scan_count<QG_WIFI_MAX;i++){
        const char *name=(const char*)list[i].ssid;
        if(!valid_text(name,32,false)) continue;
        if(nearby(&state,name)) continue;
        int j=state.scan_count++;
        SET_TEXT(state.scan[j].ssid,name);
        state.scan[j].rssi=list[i].rssi;
        state.scan[j].channel=list[i].primary;
        state.scan[j].security=classify_wifi(list[i].authmode);
    }
    ESP_LOGI(TAG,"scan completed=%d results=%d",success,state.scan_count);
    if(!success) SET_TEXT(state.error,"扫描失败");
    else if(!state.scan_count) SET_TEXT(state.error,"未发现网络");
    changed();
    give();
    free(list);
    if(!state.portal && !state.connected){stop_radio();later();}
}
static void set_power(bool on,bool forget)
{
    stop_radio();
    take();
    options_t next=opts;
    next.enabled=on;
    if(forget) memset(&next.wifi,0,sizeof next.wifi);
    state.error[0]=0;
    if(save("config1",&next,sizeof next)) opts=next;
    state.enabled=opts.enabled;
    state.configured=opts.wifi.ssid[0]!=0;
    SET_TEXT(state.ssid,opts.wifi.ssid);
    state.scan_count=0;
    changed();
    give();
    retry_delay=3;
    if(on && !forget && opts.wifi.ssid[0]) connect_wifi(false);
}


static void handle_request(req_t request)
{
    switch(request.op){
    case WIRE:
        if(state.portal)break;
        if(server)stop_portal();
        if(request.arg && state.connected && state.ip[0]){
            if(!serve(false)){stop_portal();problem("无线管理启动失败");break;}
            take();state.wireless=true;state.pair_code=qg_wire_pin();changed();give();
        }
        break;
    case SETUP:
        if(request.arg){if(!state.portal) open_portal();}
        else if(state.portal){
            if(state.connected){
                stop_portal();
                if(esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK) connect_wifi(false);
            }else if(opts.enabled && opts.wifi.ssid[0]) connect_wifi(false);
            else stop_radio();
        }
        break;
    case PHONE_JOIN:
        if(state.portal){
            take();state.phone_joined=request.arg!=0;changed();give();
            ESP_LOGI(TAG,"setup phone joined=%d",state.phone_joined);
        }
        break;
    case CHECK_WIFI:
        if(state.portal && !state.connected && !trying){
            // Let the POST response leave before an AP channel change.
            vTaskDelay(pdMS_TO_TICKS(250));
            if(state.scanning || !pending.ssid[0]) setup_failed(QG_SETUP_FAILED,"请稍后重试");
            else connect_wifi(true);
        }
        break;
    case POWER: set_power(request.arg!=0,false); break;
    case FORGET: set_power(opts.enabled,true); break;
    case RETRY:
        if(!opts.enabled) set_power(true,false);
        else connect_wifi(false);
        break;
    case SCAN: scan_wifi(); break;
    case SCAN_DONE: scan_done(); break;
    case GOT_IP: acquired_ip(); break;
    case DISCONNECTED:
        if(started && (state.connected || state.connecting)){
            if(state.connecting && request.arg==WIFI_REASON_ASSOC_LEAVE) break;
            wifi_ap_record_t current;
            if(esp_wifi_sta_get_ap_info(&current)==ESP_OK) break;
            ESP_LOGI(TAG,"station disconnected reason=%u trial=%d",(unsigned)request.arg,trying);
            switch(request.arg){
            case WIFI_REASON_NO_AP_FOUND: failed("未找到网络，请检查名称或靠近路由器");break;
            case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
            case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: failed("加密方式不匹配，请检查网络和密码");break;
            case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
            case WIFI_REASON_BEACON_TIMEOUT: failed("信号弱，请靠近路由器重试");break;
            case WIFI_REASON_AUTH_EXPIRE:
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT: failed("认证失败，请检查密码");break;
            case WIFI_REASON_ASSOC_FAIL: failed("路由器拒绝连接，请重试");break;
            case WIFI_REASON_CONNECTION_FAIL: failed("连接未完成，请检查密码和路由器");break;
            default: failed(trying?"网络连接中断，请重试":"无线网络已断开");break;
            }
        }
        break;
    case TIME_SYNC:
        clock_changed();
        take();
        if(!state.weather.valid) weather_at=0;
        give();
        break;
    case WEATHER: if(request.arg)weather_at=ms()+1000;else start_forecast(true); break;
    case TOGGLE: toggle_event(request.arg); break;
    }
}
static void network_task(void *context)
{
    (void)context;
    int64_t next_day_check=0,next_signal_check=0;
    retry_delay=3;
    if(opts.enabled && opts.wifi.ssid[0]) connect_wifi(false);
    for(;;){
        req_t request;
        if(xQueueReceive(commands,&request,pdMS_TO_TICKS(state.portal?50:250))) handle_request(request);
        int64_t now=ms();
        if(now>=next_day_check){roll_day();next_day_check=now+1000;}
        if(portal_startup && now>=portal_startup){
            portal_startup=0;
            bool dns_ready=portal_dns_start(ap);
            ESP_LOGI(TAG,"setup ready, captive DNS=%d",dns_ready);
            if(!state.scanning) scan_wifi();
        }
        if(state.portal) portal_dns_poll();
        if(state.wireless){
            unsigned current=qg_wire_pin();
            if(!qg_wire_live() || !state.connected)stop_portal();
            else if(current!=state.pair_code){
                take();state.pair_code=current;changed();give();
            }
        }
        if(portal_end && now>=portal_end) handle_request((req_t){SETUP,0});
        if(connect_deadline && now>=connect_deadline){
            wifi_ap_record_t current;
            failed(esp_wifi_sta_get_ap_info(&current)==ESP_OK?"获取地址超时，请检查路由器":"连接超时，请靠近路由器重试");
        }
        if(try_at && now>=try_at && !state.scanning) connect_wifi(false);
        if(state.scanning && now>=scan_deadline){
            esp_wifi_scan_stop();
            scan_done();
        }
        if(state.connected && now>=next_signal_check){
            wifi_ap_record_t record;
            if(esp_wifi_sta_get_ap_info(&record)==ESP_OK){
                take();
                if(abs(state.rssi-record.rssi)>=4){state.rssi=record.rssi;changed();}
                give();
            }else failed("无线网络已断开");
            next_signal_check=now+15000;
        }
        if(state.connected && now>=weather_at && opts.city[0]) start_forecast(false);
    }
}

static void restore(void)
{
    have_store=nvs_open_from_partition("qg_prefs","network",NVS_READWRITE,&store)==ESP_OK;
    if(!load("config1",&opts,sizeof opts) || opts.version!=1 || opts.enabled>1 ||
       opts.zone < -720 || opts.zone>840 || opts.zone%15 || opts.city[64] || opts.wifi.ssid[32] ||
       opts.wifi.key[64] || !valid_text(opts.city,64,true) || !valid_text(opts.wifi.ssid,32,true) ||
       !valid_text(opts.wifi.key,63,true))
        opts=(options_t){.version=1,.zone=480,.enabled=1};
    if(!load("agenda1",&calendar,sizeof calendar) || !readable_calendar(&calendar)) memset(&calendar,0,sizeof calendar);
    qg_weather_t *w=&state.weather;
    if(!opts.city[0] || !load("forecast1",w,sizeof *w) || !readable_weather(w) ||
       strcmp(w->city,opts.city)){
        memset(w,0,sizeof *w);
        SET_TEXT(w->city,opts.city);
    }
    w->cached=w->valid;
    w->busy=false;
    state.enabled=opts.enabled;
    state.configured=opts.wifi.ssid[0]!=0;
    SET_TEXT(state.ssid,opts.wifi.ssid);
    if(!have_store) SET_TEXT(state.error,"本地存储不可用");
    state.revision=1;
    set_zone(opts.zone);
    struct tm local={0};
    if(board_rtc_read(&local)){
        local.tm_isdst=-1;
        struct timeval tv={.tv_sec=mktime(&local)};
        if(tv.tv_sec>0) settimeofday(&tv,NULL);
    }
    roll_day();
}
#ifdef QG_PORTAL_TEST
#include "../tests/portal_device.inc"
#endif
void qg_net_init(void)
{
    if(mu) return;
    // The default driver logs may contain the network name, MAC addresses,
    // DHCP leases and full request URLs. Do this before any radio is started.
    static const char *const private_tags[]={
        "wifi","wpa","wifi_init_default","wifi_netif","esp_netif_handlers","esp_netif_lwip",
        "HTTP_CLIENT","httpd_parse","httpd_txrx","httpd_uri"
    };
    for(size_t i=0;i<sizeof private_tags/sizeof private_tags[0];i++)
        esp_log_level_set(private_tags[i],ESP_LOG_NONE);
    mu=xSemaphoreCreateMutex();
    if(!mu){ESP_LOGE(TAG,"mutex allocation failed");return;}
    restore();
    commands=xQueueCreate(16,sizeof(req_t));
    if(!commands){problem("网络任务内存不足");return;}
    esp_err_t net=esp_netif_init(),events=esp_event_loop_create_default();
    if((net!=ESP_OK && net!=ESP_ERR_INVALID_STATE) || (events!=ESP_OK && events!=ESP_ERR_INVALID_STATE) ||
        esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,net_event,NULL)!=ESP_OK ||
        esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,net_event,NULL)!=ESP_OK ||
        esp_event_handler_register(IP_EVENT,IP_EVENT_AP_STAIPASSIGNED,net_event,NULL)!=ESP_OK){
        problem("网络服务初始化失败");
        return;
    }
#if CONFIG_LWIP_SNTP_MAX_SERVERS >= 2
    esp_sntp_config_t sntp=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,
        ESP_SNTP_SERVER_LIST("ntp.aliyun.com","ntp.tencent.com"));
#else
    esp_sntp_config_t sntp=ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
#endif
    sntp.start=false;
    sntp.wait_for_sync=false;
    sntp.sync_cb=sntp_done;
    sntp_ok=esp_netif_sntp_init(&sntp)==ESP_OK;
    if(!sntp_ok) problem("网络校时不可用");
    if(xTaskCreate(network_task,"qg_network",6144,NULL,NET_PRIORITY,NULL)!=pdPASS)
        problem("网络任务内存不足");
#ifdef QG_PORTAL_TEST
    else xTaskCreate(portal_test,"portal_test",6144,NULL,2,NULL);
#endif
}

