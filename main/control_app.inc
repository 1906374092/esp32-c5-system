// Host side of the signed Mac control ABI. The module lays out the controls;
// LVGL only keeps copies. No callback can unload the running ELF or switch pages.
#if defined(QG_HOST_PULSE) || defined(QG_CONTROL_PREVIEW)
_Static_assert((int)QGM_BUILD==(int)QG_CMD_BUILD && (int)QGM_SLEEP==(int)QG_CMD_SLEEP,
               "Mac shortcut wire IDs must match the SDK");
static int control_deferred;
static void control_request(int code)
{
    if(control_deferred || !(qg_shortcut(code) || code==QGM_CONNECTION || code==QGM_EDIT ||
       (code>=QGM_PROFILE&&code<QGM_PROFILE+3))){native_failed=true;return;}
    control_deferred=code;
}
static bool control_area(int x,int y,int w,int h)
{
    if(x>=0&&y>=0&&w>0&&h>0&&w<=W&&h<=H-44&&x<=W-w&&y<=H-44-h)return true;
    native_failed=true;
    return false;
}
static void control_tap(int x,int y,int w,int h,int key)
{
    if(!control_area(x,y,w,h))return;
    if(key<=0){native_failed=true;return;}
    hit(x,y,w,h,NATIVE_KEY,key);
}
static void control_icon(int x,int y,int kind,uint32_t color)
{
    int size=kind==QGM_COVER?32:24;
    if(!control_area(x,y,size,size))return;
    if(kind==QGM_COVER){sd_album(root,x,y,size);return;}
    if(kind==QGM_RECEIPT){
        sd_ack_mark=sd_icon(root,x,y,SD_CHECK,color);
        lv_obj_set_hidden(sd_ack_mark,now_ms>=sd_success_until);
        return;
    }
    int glyph;
    switch(kind){
    case QGM_OFFLINE:glyph=SD_OFF;break;
    case QGM_MAC_ICON:glyph=SD_MAC;break;
    case QGM_EDIT_ICON:glyph=SD_EDIT;break;
    case QGM_PAUSE_ICON:glyph=SD_PAUSE;break;
    default:
        if(!qg_shortcut(kind)){native_failed=true;return;}
        glyph=sd_keys[kind].glyph;break;
    }
    sd_icon(root,x,y,glyph,color);
}
static void control_volume(int x,int y,int w)
{
    if(w<100 || !control_area(x,y,w,40)){native_failed=true;return;}
    sd_icon(root,x+7,y+8,companion.flags&QG_MUTED?SD_MUTE:SD_VOLUME,WHITE);
    sd_rail_x=x+42;sd_rail_w=w-80;
    box(root,sd_rail_x,y+17,sd_rail_w,5,3,0x485A71,255);
    int level=sd_slider_value>=0?sd_slider_value:
              companion.link&&!sd_locked()?companion.volume:255;
    char label[8]="--";
    if(level<=100){
        int fill=sd_rail_w*level/100;
        sd_volume_fill=box(root,sd_rail_x,y+17,fill,5,3,SD_MINT,255);
        sd_volume_thumb=box(root,sd_rail_x+fill-5,y+14,11,11,6,SD_MINT,255);
        snprintf(label,sizeof label,"%d",level);
    }
    sd_volume_value=mid(root,x+w-36,y+11,34,F14,WHITE,label);
    sd_tap(x+37,y,w-42,40,SD_VOLUME_SET);
}

static void control_app_render(int key)
{
    qg_control_t control={
        .version=QG_CONTROL_VERSION,.flags=companion.flags,.profile=sd_profile,
        .link=companion.link,.pending=sd_wait?sd_pending_id:0,
        .icon=control_icon,.tap=control_tap,.volume=control_volume,.request=control_request
    };
    for(int i=0;i<8;i++)control.keys[i]=sd_key(i);
    if(companion.link&&!sd_locked())memcpy(control.title,companion.title,sizeof control.title);
    const qg_sdk_t api={
        .abi=QG_ABI,.width=W,.height=H-44,.action=key,.state=saved_native[planned],
        .box=app_box,.text=app_text,.button=app_button,.format=snprintf,.result=app_result,
#ifdef QG_HOST_SERVICES
        .services=qg_services_api(&sys,net.connected,net.rssi,land()),
#endif
        .control=&control
    };
    if(key==0){
        sd_ack_mark=sd_volume_fill=sd_volume_thumb=sd_volume_value=NULL;
        sd_slider_value=-1;
    }
    control_deferred=0;native_failed=false;
    bool ok=qg_native_call(&api);
    int request=control_deferred;
    control_deferred=0;
    if(!ok || native_failed || (!key&&request)){
        go(HOME);message("应用绘制失败");return;
    }
    if(!request)return;
    if(request>=QGM_PROFILE && request<QGM_PROFILE+3){
        sd_profile=request-QGM_PROFILE;draw();
    }else if(request==QGM_CONNECTION)sd_action(SD_OPEN+SD_CONNECTION);
    else if(request==QGM_EDIT)sd_action(SD_EDIT_KEY);
    else sd_action(request);
}
#endif
