// Included by apps_ui.inc. The weather service owns the forecast, never a view.
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
EMBED(weather);
#include "assets/weather_assets.h"

enum { WX_HOURLY=150, WX_DAILY, WX_NOW, WX_HOUR0, WX_DAY0=WX_HOUR0+QG_HOURS };
enum { WX_CLOUD, WX_SUN, WX_GRAY, WX_RAIN, WX_NIGHT, WX_SNOW, WX_STORM, WX_FOG, WX_UNKNOWN,
       WX_BACK, WX_DOWN, WX_REFRESH, WX_LOW, WX_HIGH, WX_DIGIT, WX_MINUS=WX_DIGIT+10, WX_DEGREE };
static bool wx_daily;
static int wx_index;
static uint16_t *wx_pixels;
static int wx_last=-1;
static lv_image_dsc_t wx_bg;
static void weather_reset(void)
{
    wx_daily=false;
    wx_index=0;
}
static void weather_release(void)
{
    free(wx_pixels);
    wx_pixels=NULL;
    wx_last=-1;
    wx_bg.data=NULL;
}
static bool weather_action(int code)
{
    if(code<WX_HOURLY || code>=WX_DAY0+3) return false;
    bool daily=code==WX_DAILY || code>=WX_DAY0;
    int index=code>=WX_DAY0?code-WX_DAY0:code>=WX_HOUR0?code-WX_HOUR0:0;
    if(wx_daily==daily && wx_index==index)return true;
    wx_daily=daily;wx_index=index;
    draw();
    return true;
}

// One decoded scene at a time. The generated packets contain either a repeated
// RGB565 value or a literal span. Both input and output lengths are checked.
static bool wx_decode(int index)
{
    if(wx_last==index) return true;
    const int w=wx_scene_map[index].w,h=wx_scene_map[index].h;
    if(w!=W || w*h>480*176) return false;
    if(!wx_pixels){
#ifdef ESP_PLATFORM
        wx_pixels=heap_caps_malloc(480*176*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        wx_pixels=malloc(480*176*2);
#endif
        if(!wx_pixels) return false;
    }
    wx_last=-1;
    const uint8_t *src=weather_start+wx_scene_map[index].offset,*end=src+wx_scene_map[index].size;
    uint16_t *dest=wx_pixels,*limit=wx_pixels+w*h;
    while(src<end){
        unsigned tag=*src++,count=(tag&127)+1;
        if(count>(size_t)(limit-dest)) return false;
        if(tag&128){
            if(end-src<2) return false;
            uint16_t pixel=src[0]|(src[1]<<8);
            src+=2;
            for(unsigned i=0;i<count;i++) *dest++=pixel;
        }else{
            if(2*count>(size_t)(end-src)) return false;
            memcpy(dest,src,2*count);
            src+=2*count;
            dest+=count;
        }
    }
    if(dest!=limit) return false;
    wx_bg=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=w,.h=h,.stride=w*2},.data_size=w*h*2,.data=(const uint8_t *)wx_pixels};
    wx_last=index;
    return true;
}

static int wx_condition(const char *name,int hour)
{
    bool night=hour>=18 || (hour>=0 && hour<6);
    if(!strcmp(name,"晴")) return night?WX_NIGHT:WX_SUN;
    if(strstr(name,"云")) return night?WX_NIGHT:WX_CLOUD;
    if(strstr(name,"雪")) return WX_SNOW;
    if(strstr(name,"雷")) return WX_STORM;
    if(strstr(name,"雨")) return WX_RAIN;
    if(strstr(name,"雾")) return WX_FOG;
    return !strcmp(name,"阴")?WX_GRAY:WX_UNKNOWN;
}
static int wx_width(const char *txt,const lv_font_t *f)
{
    lv_point_t size;
    lv_text_get_size(&size,txt,f,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    return size.x;
}
static void wx_sprite(int x,int y,int n)
{
    lv_obj_t *o=image(root,x,y,&wx_sprites[n]);
    if(n>=WX_DIGIT) lv_obj_set_style_image_recolor(o,col(0xffffff),0);
}
static void wx_header(const qg_weather_t *w,const char *suffix)
{
    wx_sprite(16,15,WX_BACK);
    hit(4,3,44,47,GO_BACK,0);
    char stamp[48];
    bool old=!net.connected || w->cached;
    if(w->busy) strcpy(stamp,"更新中");
    else if(!w->valid) stamp[0]=0;
    else if(old) snprintf(stamp,sizeof stamp,"%.5s 缓存",w->updated+5);
    else if(w->error[0]) strcpy(stamp,"更新失败");
    else snprintf(stamp,sizeof stamp,"%.5s 更新",w->updated+11);
    label(root,W-148,18,96,F14,WHITE,LV_TEXT_ALIGN_RIGHT,stamp);
    wx_sprite(W-39,16,WX_REFRESH);
    if(!w->busy) hit(W-51,3,48,47,EXTRA_ACT,XT_REFRESH);

    const char *name=w->city[0]?w->city:"天气";
    int extra=suffix?wx_width(suffix,F18):17;
    int name_w=clamp(wx_width(name,F18)+2,18,W-201-extra);
    line(51,15,name_w,F18,WHITE,name,false);
    if(suffix) left(root,51+name_w,15,extra+3,F18,WHITE,suffix);
    else wx_sprite(52+name_w,19,WX_DOWN);
    hit(49,3,name_w+extra+8,47,EXTRA_ACT,XT_PORTAL);
}
static void wx_hero(const qg_weather_t *w,int day,int temp,const char *condition)
{
    char number[16],range[48];
    snprintf(number,sizeof number,"%d",temp);
    int width=23;
    for(const char *c=number;*c;c++)width+=*c=='-'?27:37;
    int x=land()?21:clamp(125-width/2,8,181-width);
    int y=land()?60:65;
    for(const char *c=number;*c;c++){
        wx_sprite(x,y,*c=='-'?WX_MINUS:WX_DIGIT+*c-'0');
        x+=*c=='-'?27:37;
    }
    wx_sprite(x,y,WX_DEGREE);
    // Link the large number to its own date, including the first hours after midnight.
    snprintf(range,sizeof range,"最高 %d°   最低 %d°",w->daily[day].high,w->daily[day].low);
    int cx=land()?x+40:15,cy=land()?62:136;
    line(cx,cy,land()?W-cx-10:W-30,F18,WHITE,condition,!land());
    line(cx,cy+30,land()?W-cx-10:W-30,F14,WHITE,range,!land());
}
static void wx_hours(const qg_weather_t *w,int top,bool stale)
{
    int cols=land()?8:4;
    for(int i=0;i<QG_HOURS;i++){
        int x=18+i%cols*(W-34)/cols,y=top+44+i/cols*84;
        int wide=18+(i%cols+1)*(W-34)/cols-x-2;
        bool selected=i==wx_index;
        if(selected) box(root,x,y,wide,80,13,0x2D5892,255);
        int hour=atoi(w->hourly[i].time);
        char time[20],temp[20];
        if(!i&&!stale) strcpy(time,"现在");
        else snprintf(time,sizeof time,"%d时",hour);
        snprintf(temp,sizeof temp,"%d°",i?w->hourly[i].temp:w->current);
        mid(root,x,y+3,wide,F14,selected?WHITE:0xD4E1FD,time);
        wx_sprite(x+(wide-32)/2,y+23,wx_condition(i?w->hourly[i].condition:w->condition,hour));
        mid(root,x,y+52,wide,wx_width(temp,F18)>wide?F14:F18,WHITE,temp);
        hit(x,y,wide,80,EXTRA_ACT,WX_HOUR0+i);
    }
}
static const char *wx_day_name(const qg_weather_t *w,int i,bool stale)
{
    static const char *const names[]={"今天","明天","后天"};
    return stale?w->daily[i].date:names[i];
}
static void wx_days(const qg_weather_t *w,int top,bool stale)
{
    for(int i=0;i<3;i++){
        int wide=land()?143:280,x=20+(land()?148*i:0),y=top+44+(land()?0:i*56);
        int height=land()?80:51;
        if(i==wx_index)box(root,x,y,wide,height,13,0x2D5892,255);
        const char *name=wx_day_name(w,i,stale),*cond=w->daily[i].condition;
        char range[36];snprintf(range,sizeof range,"%d° / %d°",w->daily[i].low,w->daily[i].high);
        if(land()){
            left(root,x+11,y+12,51,stale?F14:F18,WHITE,name);
            label(root,x+59,y+14,76,F14,0xd1e1f2,LV_TEXT_ALIGN_RIGHT,cond);
            wx_sprite(x+11,y+43,wx_condition(cond,-1));
            label(root,x+45,y+47,91,wx_width(range,F18)>91?F14:F18,WHITE,LV_TEXT_ALIGN_RIGHT,range);
        }else{
            left(root,x+12,y+16,52,stale?F14:F18,WHITE,name);
            wx_sprite(x+66,y+13,wx_condition(cond,-1));
            line(x+104,y+18,74,F14,0xd1e1f2,cond,false);
            label(root,x+174,y+15,100,wx_width(range,F18)>100?F14:F18,WHITE,LV_TEXT_ALIGN_RIGHT,range);
        }
        hit(x,y,wide,height,EXTRA_ACT,WX_DAY0+i);
    }
}
static void weather_screen(void)
{
    const qg_weather_t *w=&net.weather;
    if(!w->valid){
        wx_header(w,NULL);
        info_box(w->busy?"正在更新天气":"暂无预报",w->error[0]?w->error:"请通过手机设置城市并连接 Wi-Fi");
        PAIR("更新天气","设置城市",XT_REFRESH,XT_PORTAL);
        navigation_bar();
        return;
    }
    const bool stale=w->cached||!net.connected;
    int idx=wx_index;
    bool future_day=wx_daily&&idx;
    int hour=wx_daily||idx==0?atoi(w->updated+11):atoi(w->hourly[idx].time);
    int day=wx_daily?idx:hour<atoi(w->updated+11);
    const char *cond=future_day?w->daily[day].condition:idx?w->hourly[idx].condition:w->condition;
    int temp=future_day?w->daily[day].high:idx?w->hourly[idx].temp:w->current;
    int sky=wx_condition(cond,future_day?-1:hour);
    if(sky==WX_STORM) sky=WX_RAIN;
    if(sky>WX_NIGHT) sky=WX_GRAY;
    int top=land()?143:214;
    bool decoded=wx_decode((land()?0:5)+sky);
    int below=decoded?wx_bg.header.h:0;
    box(root,0,below,W,H-below,0,0x214A80,255);
    if(decoded)image(root,0,0,&wx_bg);
    char suffix[36];
    if(future_day) snprintf(suffix,sizeof suffix," · %s",wx_day_name(w,day,stale));
    else if(idx) snprintf(suffix,sizeof suffix," · %s%d时",day?"次日":"",hour);
    wx_header(w,idx?suffix:NULL);
    wx_hero(w,day,temp,cond);
    box(root,12,top,W-24,H-top-44,18,0x153D73,255);
    for(int i=0;i<2;i++){
        int x=21+54*i;
        mid(root,x,top+10,54,F14,i==wx_daily?WHITE:0xC5D8F1,i?"三日":"逐时");
        if(i==wx_daily) box(root,x+16,top+34,22,3,2,0xA2D8FF,255);
        hit(x,top,54,44,EXTRA_ACT,i?WX_DAILY:WX_HOURLY);
    }
    if(idx){
        mid(root,W-111,top+10,96,F14,0xBDEBFF,"回到现在");
        hit(W-113,top,108,44,EXTRA_ACT,WX_NOW);
    }else label(root,W-146,top+10,120,F14,0xD4E1FD,LV_TEXT_ALIGN_RIGHT,"Open-Meteo");
    if(wx_daily) wx_days(w,top,stale);
    else wx_hours(w,top,stale);
    navigation_bar();
}
