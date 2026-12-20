// RGB565 snapshots are optional. All allocation failures retain the normal LVGL path.
// Capture the frame as LVGL submits strips, before the driver swaps byte order.
typedef struct {
    shell_prefs_t prefs;
    int battery,style,grid,year,month,day,hour,minute,current;
    uint32_t wallpaper,widget_key;
    bool charging,has_wall,clock,wifi,connecting,portal,forecast,cached;
    char condition[sizeof net.weather.condition];
} desktop_key_t;
typedef struct {
    desktop_key_t key;
    lv_image_dsc_t image;
    target_t hit[23];
    int count, pages, rows;
    bool valid;
} desktop_cache_t;
// One lazy slot per desktop and one for the app drawer. Drop the extra
// pages outside the shell so media and ELF apps have their original budget.
static EXT_RAM_BSS_ATTR desktop_cache_t desktops[2+WG_PAGES];
static desktop_cache_t *capture;
static bool showing_snapshot;
static void *pixel_memory(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    return malloc(bytes);
#endif
}
static lv_image_dsc_t rgb_image(void *data,int w,int h)
{
    return (lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=w,.h=h,.stride=w*2},.data_size=w*h*2,.data=data};
}
void ui_capture(int x,int y,int width,int height,const uint16_t *pixels)
{
    desktop_cache_t *c=capture;
    if(!c)return;
    if(x || width!=W || y!=c->rows || height<=0 || y+height>H || pressed_box){
        capture=NULL;return;
    }
    memcpy((uint16_t*)c->image.data+y*W,pixels,(size_t)W*height*2);
    c->rows+=height;
    if(c->rows==H){c->valid=true;capture=NULL;}
}
static void discard_desktops(void)
{
    capture=NULL;
    for(unsigned i=0;i<2+WG_PAGES;i++)desktops[i].valid=false;
}
static bool desktop_restore(void)
{
    capture=NULL;
    showing_snapshot=false;
    if(page!=HOME && page!=LIBRARY && page!=RECENTS){
        for(int i=1;i<=WG_PAGES;i++){
            desktop_cache_t *extra=&desktops[i+1];
            if(i==widget_page||!extra->image.data)continue;
            free((void *)extra->image.data);
            extra->image=(lv_image_dsc_t){0};
            extra->valid=false;
        }
    }
    if((page!=HOME && page!=LIBRARY) || (page==HOME && widget_page && widget_editing) || notice || s->focus_state==FOCUS_RUNNING ||
       s->focus_state==FOCUS_PAUSED || pressed)return false;
    desktop_cache_t *c=&desktops[page==LIBRARY?1:widget_page?1+widget_page:0];
    desktop_key_t k;
    memset(&k,0,sizeof k);
    k.prefs=s->prefs;
    k.battery=sys.battery;k.charging=sys.charging;k.style=style;k.wallpaper=media.wall_revision;
    k.has_wall=media.has_wall;k.grid=grid_page;
    if(page==HOME){
        k.widget_key=widget_page?widgets_cache_key():0;
        k.year=sys.local.tm_year;k.month=sys.local.tm_mon;k.day=sys.local.tm_mday;
        k.hour=sys.local.tm_hour;k.minute=sys.local.tm_min;k.clock=sys.rtc_valid;
        k.wifi=net.connected;k.connecting=net.connecting;k.portal=net.portal;
        k.forecast=net.weather.valid;k.current=net.weather.current;k.cached=net.weather.cached;
        memcpy(k.condition,net.weather.condition,sizeof k.condition);
    }
    if(c->valid && !memcmp(&k,&c->key,sizeof k)){
        image(root,0,0,&c->image);
        memcpy(targets,c->hit,sizeof(*targets)*c->count);
        target_count=c->count;grid_pages=c->pages;
        showing_snapshot=true;
        if(page==HOME && widget_page)widgets_restore_live();
        return true;
    }
    c->valid=false;
    void *p=(void*)c->image.data;
    if(!p)p=pixel_memory(480*320*2);
    if(p){
        c->image=rgb_image(p,W,H);
        c->key=k;c->rows=0;
        capture=c;
        lv_obj_invalidate(root);
    }
    return false;
}
static void desktop_commit(void)
{
    if(!capture)return;
    if(target_count>sizeof(capture->hit)/sizeof(capture->hit[0])){capture=NULL;return;}
    memcpy(capture->hit,targets,sizeof(*targets)*target_count);
    capture->count=target_count;capture->pages=grid_pages;
}

// A solid underlay needs just one reusable line, including the rounded cutouts.
enum { TASK_BG=0x263B63, CARD_RADIUS=18 };
static EXT_RAM_BSS_ATTR uint16_t task_line[480];
static int task_height(void){return land()?170:250;}
static int task_index(int i){
    int n=s->recent_count,idx=center+i-1;
    return n>=3?(idx+n)%n:idx;
}

// Keep at most three card faces. During horizontal motion the fixed wallpaper and
// the visible scanlines are copied directly to the alternating LCD buffers.
typedef struct {
    lv_draw_buf_t *face;
    app_id_t app;
    int seconds,brightness,state;
    char title[20],detail[64];
} card_cache_t;
static EXT_RAM_BSS_ATTR card_cache_t faces[3];
static bool moving_ready,faces_pending;
static int last_dx,paint_dx;
static uint8_t rounded[CARD_RADIUS];
static void free_faces(void)
{
    for(int i=0;i<3;i++)if(faces[i].face){
        lv_draw_buf_destroy(faces[i].face);
        faces[i].face=NULL;
    }
    moving_ready=false;
}
static void prepare_cards(void)
{
    if(!platform.paint || !cards[1] || notice || s->focus_state==FOCUS_RUNNING)return;
    for(int i=0;i<3;i++){
        if(!cards[i])continue;
        app_id_t id=s->recent[task_index(i)];
        card_cache_t *c=&faces[i];
        int sec=id==APP_FOCUS?shell_focus_seconds(s,now_ms):0;
        const char *detail=id==APP_FOCUS||id==APP_SETTINGS?"":card_status(id);
        if(c->face && c->app==id && c->seconds==sec && c->brightness==s->prefs.brightness &&
           c->state==(int)s->focus_state && c->face->header.w==card_gap-16 &&
           !strcmp(c->title,app_title(id)) && !strcmp(c->detail,detail))continue;
        if(c->face)lv_draw_buf_destroy(c->face);
        c->face=lv_snapshot_take(cards[i],LV_COLOR_FORMAT_RGB565);
        if(!c->face || c->face->header.w!=card_gap-16 || c->face->header.h!=task_height()){
            free_faces();return;
        }
        c->app=id;c->seconds=sec;c->state=s->focus_state;c->brightness=s->prefs.brightness;
        snprintf(c->title,sizeof c->title,"%s",app_title(id));
        snprintf(c->detail,sizeof c->detail,"%s",detail);
    }
    if(!task_line[0]){
        const uint16_t rgb=lv_color_to_u16(col(TASK_BG));
        for(int x=0;x<480;x++)task_line[x]=rgb;
    }
    for(int y=0;y<CARD_RADIUS;y++){
        int dx=0;
        while((dx+1)*(dx+1)+(CARD_RADIUS-y)*(CARD_RADIUS-y)<=CARD_RADIUS*CARD_RADIUS)dx++;
        rounded[y]=CARD_RADIUS-dx;
    }
    moving_ready=true;
}
static void compose_cards(uint16_t *dst,int x,int y,int width)
{
    int row=y-card_y,h=task_height();
    int edge=row<h-1-row?row:h-1-row;
    int margin=edge<CARD_RADIUS?rounded[edge]:0, right=x+width, pos=x;
    const uint16_t *wall=task_line;
    for(int i=0;i<3;i++){
        if(!cards[i])continue;
        int left=card_x[i]+paint_dx;
        int a=clamp(left+margin,x,right);
        int b=clamp(left+card_gap-16-margin,x,right);
        if(a>=b)continue;
        if(a>pos)memcpy(dst+pos-x,wall+pos,(a-pos)*2);
        const lv_draw_buf_t *p=faces[i].face;
        const uint16_t *line=(const uint16_t*)(p->data+row*p->header.stride);
        memcpy(dst+a-x,line+(a-left),(b-a)*2);
        pos=b;
    }
    if(pos<right)memcpy(dst+pos-x,wall+pos,(right-pos)*2);
}
static bool move_cards(int dx)
{
    if(!moving_ready)return false;
    if(last_dx==dx)return true;
    const int first=cards[0]?0:1,last=cards[2]?2:1;
    int x=clamp(card_x[first]+(dx<last_dx?dx:last_dx),0,W);
    int end=clamp(card_x[last]+card_gap-16+(dx>last_dx?dx:last_dx),0,W);
    paint_dx=dx;
    if(!platform.paint(x,card_y,end-x,task_height(),compose_cards)){
        moving_ready=false;
        lv_obj_invalidate(root);
        return false;
    }
    last_dx=dx;
    return true;
}

// Present the real task page first, then prepare the optional three sprites.
void ui_render_idle(void)
{
    if(pressed || sleeping || notice)return;
    if(faces_pending && page==RECENTS){
        faces_pending=false;
        lv_refr_now(NULL);
        prepare_cards();
    }
}
