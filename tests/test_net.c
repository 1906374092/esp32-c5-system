// Exercises the actual phone request and Open-Meteo parsers without using a network.
#include "qg_net_data.h"
#include <assert.h>

static void test_clock(void)
{
    assert(valid_date("2024-02-29") && !valid_date("2026-02-29") && !valid_date("2026-04-31"));
    assert(valid_time("23:59") && !valid_time("25:78") && !valid_time("1:20"));
    assert(valid_text("栖光",6,false) && !valid_text("栖光",5,false));
    assert(!valid_text("\xc0\x80",8,false) && !valid_text("\xf0\x92\x80",15,true));
    assert(!valid_text("\xed\xa0\x80",10,true) && !valid_text("a\nb",8,false));
    struct tm tm;
    time_t epoch=0;
    set_zone(480);localtime_r(&epoch,&tm);assert(tm.tm_hour==8);
    set_zone(-210);localtime_r(&epoch,&tm);assert(tm.tm_hour==20 && tm.tm_min==30);
}

static void test_portal(void)
{
    const char *good="{\"title\":\"{花}\"}",*nested="{\"x\":{\"x\":0}}",*zero="{\"x\":\"\\u0000\"}";
    assert(flat_request(good,strlen(good)) && !flat_request(nested,strlen(nested)));
    assert(!flat_request(zero,strlen(zero)) && !flat_request("[]",2));
    wifi_account_t trial={0};
    cJSON *o=cJSON_Parse("{\"ssid\":\"测试\",\"key\":\"12345678\"}");
    assert(!read_wifi(o,&trial) && !strcmp(trial.ssid,"测试"));
    cJSON_Delete(o);
    o=cJSON_Parse("{\"ssid\":\"新网络\",\"key\":\"short\"}");
    assert(read_wifi(o,&trial) && !strcmp(trial.ssid,"测试"));
    cJSON_Delete(o);
    qg_net_state_t state={.scan_count=1,.scanning=true,.ap_key="do-not-serialize",
        .phase=QG_SETUP_FAILED,.error="请检查密码",.scan={{.ssid="测试",.rssi=-51,.channel=36,.security=QG_WIFI_PERSONAL}}};
    o=cJSON_CreateObject();
    assert(setup_status(o,&state));
    assert(!strcmp(json_string(o,"phase"),"failed") && cJSON_IsTrue(JSON_GET(o,"scanning")));
    assert(!strcmp(json_string(o,"error"),state.error));
    cJSON *first=cJSON_GetArrayItem(JSON_GET(o,"networks"),0);
    assert(!strcmp(json_string(first,"ssid"),"测试") && JSON_GET(first,"rssi")->valueint==-51);
    assert(!strcmp(json_string(first,"security"),"personal") && JSON_GET(first,"channel")->valueint==36);
    assert(!nearby(&state,"隐藏网络") && !check_security(NULL,&trial));
    assert(!check_security(nearby(&state,trial.ssid),&trial));
    state.scan[0].security=QG_WIFI_OPEN;
    assert(check_security(&state.scan[0],&trial));
    trial.key[0]=0;
    assert(!check_security(&state.scan[0],&trial));
    state.scan[0].security=QG_WIFI_PERSONAL;
    assert(check_security(&state.scan[0],&trial));
    state.scan[0].security=QG_WIFI_ENTERPRISE;
    assert(check_security(&state.scan[0],&trial));
    char *body=cJSON_PrintUnformatted(o);
    assert(!strstr(body,state.ap_key) && !strstr(body,"key") && !strstr(body,"events"));
    cJSON_free(body);
    cJSON_Delete(o);
}

static bool edit(calendar_t *agenda,unsigned id,const char *day,const char *when,bool remove)
{
    cJSON *obj=cJSON_CreateObject();
    cJSON_AddNumberToObject(obj,"id",id);
    cJSON_AddStringToObject(obj,"title","事项");
    cJSON_AddStringToObject(obj,"date",day);
    cJSON_AddStringToObject(obj,"time",when);
    cJSON_AddBoolToObject(obj,"done",false);
    bool ok=!calendar_edit(agenda,obj,remove);
    cJSON_Delete(obj);
    return ok;
}
static void test_agenda(void)
{
    calendar_t entries={0};
    qg_net_state_t snapshot={0};
    const char *today="2026-12-19",*tomorrow="2026-12-20";
    assert(edit(&entries,0,today,"18:30",false));
    assert(edit(&entries,0,today,"08:30",false));
    assert(edit(&entries,0,tomorrow,"06:00",false));
    assert(!edit(&entries,0,today,"24:00",false));
    entries.entries[find_event(&entries,2)].done=true;
    calendar_t reload;
    memcpy(&reload,&entries,sizeof entries);
    assert(readable_calendar(&reload));
    calendar_today(&reload,today,&snapshot);
    assert(snapshot.event_count==2 && snapshot.events[0].id==2 && snapshot.events[0].done);
    assert(edit(&reload,1,today,"00:00",true));
    assert(!edit(&reload,1,today,"00:00",true));
    assert(edit(&reload,2,tomorrow,"07:00",false));
    calendar_today(&reload,today,&snapshot);
    assert(snapshot.event_count==0);
    calendar_today(&reload,tomorrow,&snapshot);
    assert(snapshot.event_count==2 && snapshot.events[1].id==2 && !snapshot.events[1].done);
    for(int i=2;i<QG_EVENTS_MAX;i++) assert(edit(&reload,0,tomorrow,"08:00",false));
    assert(!edit(&reload,0,tomorrow,"08:00",false));
    reload.count++;
    assert(!readable_calendar(&reload));
}

static void test_weather(void)
{
    const char *data="{\"current\":{\"time\":\"2026-12-19T21:45\",\"temperature_2m\":4,\"weather_code\":55},"
        "\"hourly\":{\"time\":[\"2026-12-19T21:00\",\"2026-12-19T22:00\",\"2026-12-19T23:00\","
        "\"2026-12-20T00:00\",\"2026-12-20T01:00\",\"2026-12-20T02:00\",\"2026-12-20T03:00\",\"2026-12-20T04:00\"],"
        "\"temperature_2m\":[4.1,4,3.8,3.8,3.5,3.2,2.8,2.6],\"weather_code\":[55,55,53,53,53,51,51,51]},"
        "\"daily\":{\"time\":[\"2026-12-19\",\"2026-12-20\",\"2026-12-21\"],\"temperature_2m_max\":[7.9,6.8,5.8],"
        "\"temperature_2m_min\":[3.8,0.6,-1.9],\"weather_code\":[61,53,3]}}";
    qg_weather_t w={0};
    cJSON *json=cJSON_Parse(data);
    assert(parse_weather(json,&w) && readable_weather(&w));
    assert(!strcmp(w.updated,"2026-12-19 21:45") && w.current==4);
    assert(!strcmp(w.hourly[7].time,"04:00") && !strcmp(w.daily[2].date,"12-21") && w.daily[2].low==-2);
    w.hourly[0].time[5]='!';
    assert(!readable_weather(&w));
    cJSON_DeleteItemFromObject(json,"daily");
    assert(!parse_weather(json,&w) && !w.valid);
    cJSON_Delete(json);
    assert(!parse_weather(NULL,&w));
}

int main(void)
{
    test_clock();
    test_portal();
    test_agenda();
    test_weather();
    puts("Network data tests passed: timezone, phone requests, local agenda, cached forecasts");
}
