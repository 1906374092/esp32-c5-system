#pragma once
// Shared with the offline regression suite. No network, flash or scheduler calls.
#include "qg_net.h"
#include "cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void copy_text(char *dst,const char *src,size_t capacity)
{
    size_t n=strlen(src);
    if(n>=capacity) n=capacity-1;
    memcpy(dst,src,n);
    dst[n]=0;
}
#define SET_TEXT(dest,src) copy_text((dest),(src),sizeof(dest))
#define JSON_GET(o,k) cJSON_GetObjectItemCaseSensitive(o,k)

typedef struct { char ssid[33], key[65]; } wifi_account_t;
typedef struct { uint32_t next_id, count; qg_event_t entries[QG_EVENTS_MAX]; } calendar_t;

static void set_zone(int minutes)
{
    char tz[24];
    // POSIX TZ has an inverted sign. Support 15-minute and half-hour offsets.
    snprintf(tz,sizeof tz,"QGT%c%d:%02d",minutes<0?'+':'-',abs(minutes)/60,abs(minutes)%60);
    setenv("TZ",tz,1);
    tzset();
}
static bool valid_text(const char *s, size_t max, bool allow_empty)
{
    if(!s || (!allow_empty && !s[0]) || strlen(s)>max) return false;
    // Accept complete Unicode scalar values only. Never feed malformed SSIDs to the UI.
    for(const unsigned char *p=(const unsigned char*)s; *p; ){
        int c=*p++;
        if(c<32 || c==127) return false;
        if(c<128) continue;
        if(c<194 || c>244) return false;
        if((c==224 && *p<160) || (c==237 && *p>=160) ||
           (c==240 && *p<144) || (c==244 && *p>=144)) return false;
        for(int n=(c<224?1:c<240?2:3);n;n--) if((*p++&192)!=128) return false;
    }
    return true;
}
static bool valid_date(const char *s)
{
    if(!s || strlen(s)!=10 || s[4]!='-' || s[7]!='-') return false;
    for(int i=0;i<10;i++) if(i!=4 && i!=7 && (s[i]<'0'||s[i]>'9')) return false;
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    int y=atoi(s),m=atoi(s+5),d=atoi(s+8);
    return y>=2000 && y<2100 && m>=1 && m<=12 && d>=1 && d<=days[m-1]+(m==2 && y%4==0);
}
static bool valid_time(const char *s)
{
    return s && strlen(s)==5 && s[2]==':' && strspn(s,"0123456789")==2 &&
           strspn(s+3,"0123456789")==2 && atoi(s)<24 && atoi(s+3)<60;
}
static void calendar_today(const calendar_t *calendar,const char *today,qg_net_state_t *state)
{
    state->event_count=0;
    for(uint32_t i=0;i<calendar->count;++i){
        const qg_event_t *e=&calendar->entries[i];
        if(strcmp(e->date,today)) continue;
        int n=state->event_count++;
        while(n && strcmp(e->time,state->events[n-1].time)<0) {
            state->events[n]=state->events[n-1]; n--;
        }
        state->events[n]=*e;
    }
}
static const char *json_string(const cJSON *o,const char *key)
{
    return cJSON_GetStringValue(JSON_GET(o,key));
}
static bool number(const cJSON *value,double low,double high)
{
    return cJSON_IsNumber(value) && value->valuedouble>=low && value->valuedouble<=high;
}
static int find_event(const calendar_t *calendar,uint32_t id)
{
    for(uint32_t i=0;i<calendar->count;i++) if(calendar->entries[i].id==id) return (int)i;
    return -1;
}
static const char *sky(int code)
{
    if(code==0) return "晴";
    if(code==1) return "晴间多云";
    if(code==2) return "多云";
    if(code==3) return "阴";
    if(code==45 || code==48) return "雾";
    if(code>=95) return "雷雨";
    if((code>=71 && code<=77) || code==85 || code==86) return "雪";
    if(code>=80 && code<=82) return "阵雨";
    if(code>=51 && code<=57) return "毛毛雨";
    if(code>=61 && code<=67) return "雨";
    return "未知";
}
static bool read_temp_code(cJSON *temperature,cJSON *code,int *out,char text[20])
{
    if(!number(temperature,-100,80)||!number(code,0,99)) return false;
    *out=(int)lround(temperature->valuedouble);
    copy_text(text,sky(code->valueint),20);
    return true;
}
static cJSON *item(cJSON *obj,const char *array,int index)
{
    return cJSON_GetArrayItem(JSON_GET(obj,array),index);
}
static bool valid_stamp(const char *s,char separator)
{
    if(!s || strlen(s)!=16 || s[10]!=separator || !valid_time(s+11)) return false;
    char date[11];
    SET_TEXT(date,s);
    return valid_date(date);
}
static bool readable_weather(const qg_weather_t *w)
{
    if(!w->valid || w->city[64] || w->updated[16] || w->condition[19] || w->error[63] ||
       !valid_stamp(w->updated,' ')) return false;
    for(int i=0;i<QG_HOURS;i++)
        if(w->hourly[i].condition[19] || w->hourly[i].time[5] || !valid_time(w->hourly[i].time)) return false;
    for(int i=0;i<3;i++) if(w->daily[i].condition[19] || w->daily[i].date[5]) return false;
    return true;
}
static bool parse_weather(cJSON *response,qg_weather_t *result)
{
    result->valid=false;
    cJSON *cur=JSON_GET(response,"current"), *hour=JSON_GET(response,"hourly"), *day=JSON_GET(response,"daily");
    const char *stamp=json_string(cur,"time");
    if(!valid_stamp(stamp,'T') ||
       !read_temp_code(JSON_GET(cur,"temperature_2m"),JSON_GET(cur,"weather_code"),
                       &result->current,result->condition)) return false;
    SET_TEXT(result->updated,stamp);
    result->updated[10]=' ';
    for(int i=0;i<QG_HOURS;i++){
        const char *time_str=cJSON_GetStringValue(item(hour,"time",i));
        if(!valid_stamp(time_str,'T') ||
           !read_temp_code(item(hour,"temperature_2m",i),item(hour,"weather_code",i),
                           &result->hourly[i].temp,result->hourly[i].condition)) return false;
        SET_TEXT(result->hourly[i].time,time_str+11);
    }
    for(int i=0;i<3;i++){
        const char *date=cJSON_GetStringValue(item(day,"time",i));
        cJSON *low=item(day,"temperature_2m_min",i);
        if(!valid_date(date) || !number(low,-100,80) ||
           !read_temp_code(item(day,"temperature_2m_max",i),item(day,"weather_code",i),
                           &result->daily[i].high,result->daily[i].condition)) return false;
        result->daily[i].low=(int)lround(low->valuedouble);
        SET_TEXT(result->daily[i].date,date+5);
    }
    result->valid=true;
    return true;
}
static const char *calendar_edit(calendar_t *next,const cJSON *obj,bool removing)
{
    const cJSON *id=JSON_GET(obj,"id"),*done=JSON_GET(obj,"done");
    const char *date=json_string(obj,"date"),*when=json_string(obj,"time"),*title=json_string(obj,"title");
    if(!number(id,0,UINT32_MAX) || floor(id->valuedouble)!=id->valuedouble ||
       (!removing && (!valid_date(date)||!valid_time(when)||!valid_text(title,96,false)||!cJSON_IsBool(done))))
        return "请检查日期、时间和标题（最多 96 字节）";
    const uint32_t key=(uint32_t)id->valuedouble;
    const char *error=NULL;
    int index=find_event(next,key);
    if((removing||key) && index<0) error="事项已删除，请刷新";
    else if(removing){
        next->entries[index]=next->entries[--next->count];
        memset(&next->entries[next->count],0,sizeof(qg_event_t));
    }else if(!key && next->count==QG_EVENTS_MAX) error="日程已满，请先删除旧事项";
    else{
        if(!key){
            index=next->count++;
            do { next->next_id++; } while(!next->next_id || find_event(next,next->next_id)>=0);
            next->entries[index].id=next->next_id;
        }
        qg_event_t *e=&next->entries[index];
        SET_TEXT(e->date,date);
        SET_TEXT(e->time,when);
        SET_TEXT(e->title,title);
        e->done=cJSON_IsTrue(done);
    }
    return error;
}
// Phone-visible state is allowlisted. Never serialize the AP key or Wi-Fi account.
static bool setup_status(cJSON *root,const qg_net_state_t *net)
{
    static const char *const phases[]={"ready","connecting","failed","connected","unsaved"};
    static const char *const security[]={"open","personal","enterprise","unsupported"};
    cJSON *networks=cJSON_AddArrayToObject(root,"networks");
    if(!networks || !cJSON_AddBoolToObject(root,"scanning",net->scanning) ||
       !cJSON_AddStringToObject(root,"phase",phases[net->phase]) ||
       !cJSON_AddStringToObject(root,"error",net->error)) return false;
    for(int i=0;i<net->scan_count;i++){
        cJSON *item=cJSON_CreateObject();
        if(!item || !cJSON_AddItemToArray(networks,item)){cJSON_Delete(item);return false;}
        if(!cJSON_AddStringToObject(item,"ssid",net->scan[i].ssid) ||
           !cJSON_AddNumberToObject(item,"channel",net->scan[i].channel) ||
           !cJSON_AddStringToObject(item,"security",security[net->scan[i].security]) ||
           !cJSON_AddNumberToObject(item,"rssi",net->scan[i].rssi)) return false;
    }
    return true;
}

static const qg_wifi_network_t *nearby(const qg_net_state_t *net,const char *ssid)
{
    for(int i=0;i<net->scan_count;i++) if(!strcmp(net->scan[i].ssid,ssid)) return &net->scan[i];
    return NULL;
}
static const char *check_security(const qg_wifi_network_t *network,const wifi_account_t *account)
{
    if(!network) return NULL; // Manually entered or hidden network.
    switch(network->security){
    case QG_WIFI_PERSONAL: return account->key[0]?NULL:"请输入这个网络的密码";
    case QG_WIFI_OPEN: return account->key[0]?"开放网络请留空密码":NULL;
    case QG_WIFI_ENTERPRISE: return "暂不支持企业认证网络";
    default: return "暂不支持此加密方式，请使用 WPA2 或 WPA3 个人网络";
    }
}

static const char *read_wifi(const cJSON *obj,wifi_account_t *pending)
{
    const char *name=json_string(obj,"ssid"),*password=json_string(obj,"key");
    if(!valid_text(name,32,false) || !valid_text(password,63,true) || (password[0] && strlen(password)<8))
        return "网络名称限 32 字节，密码限 8 至 63 字节，开放网络留空";
    memset(pending,0,sizeof *pending);
    SET_TEXT(pending->ssid,name);
    SET_TEXT(pending->key,password);
    return NULL;
}

// Requests are small flat JSON objects. Never recurse into an unbounded JSON tree.
static bool flat_request(const char *data,size_t len)
{
    bool quoted=false;
    int depth=0;
    for(size_t i=0;i<len;i++){
        if(!data[i]) return false;
        if(quoted && data[i]=='\\'){
            if(i+5<len && memcmp(data+i,"\\u0000",6)==0) return false;
            ++i;
        }else if(data[i]=='"') quoted=!quoted;
        else if(!quoted){
            if(data[i]=='[' || data[i]==']') return false;
            if(data[i]=='{' && ++depth>1) return false;
            if(data[i]=='}' && --depth<0) return false;
        }
    }
    return !quoted && !depth;
}
static bool readable_calendar(const calendar_t *calendar)
{
    if(calendar->count>QG_EVENTS_MAX) return false;
    for(uint32_t i=0;i<calendar->count;i++){
        const qg_event_t *e=&calendar->entries[i];
        if(!e->id || e->date[10] || e->time[5] || e->title[96] || !valid_date(e->date) ||
           !valid_time(e->time) || !valid_text(e->title,96,false)) return false;
    }
    return true;
}
