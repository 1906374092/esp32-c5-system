// A module emits widgets synchronously. LVGL owns the copies and never keeps
// a callback or a string pointing into an unloaded program.
enum { WIDGET_LIMIT=48 };
typedef struct {
    lv_obj_t *obj,*caption;
    int x,y,w,h,r,px,align,key;
    uint32_t bg,fg;
    bool seen,chart;
} native_widget_t;
static EXT_RAM_BSS_ATTR native_widget_t widgets[WIDGET_LIMIT];
static void *saved_native[SHELL_MAX_APPS+1];
static app_id_t pending_native;
static unsigned native_targets;
static bool native_failed;
#ifdef QG_NATIVE_TEST
static bool run_builtin;
#endif
#if defined(QG_NATIVE_TEST) || defined(QG_SERVICE_TEST) || defined(QG_WIRE_TEST) || defined(QG_PULSE_TEST) || !defined(ESP_PLATFORM)
static char native_value[64];
static void app_result(const char *value){snprintf(native_value,sizeof native_value,"%s",value);}
#else
static void app_result(const char *value){(void)value;}
#endif
static void native_forget(app_id_t id)
{
    if(id>SHELL_MAX_APPS)return;
    free(saved_native[id]);
    saved_native[id]=NULL;
}
static const lv_font_t *app_font(int size)
{
    switch(size){
        case 14:return F14;
        case 24:return F24;
        case 32:return &lv_font_montserrat_32;
        case 48:return CLOCK;
        default:return F18;
    }
}
static void app_widget(int x,int y,int w,int h,int r,int key,uint32_t bg,uint32_t fg,
                       int px,int align,const char *str)
{
    if(native_failed)return;
    if(w<1 || w>W || x<0 || x>W-w || y<0 || y>=H-44 || h<0 || h>H-44-y ||
       (str && strnlen(str,256)==256)){native_failed=true;return;}
    native_widget_t *widget=NULL;
    for(int i=0;i<WIDGET_LIMIT;i++){
        native_widget_t *v=&widgets[i];
        if(v->seen)continue;
        if(!v->obj){if(!widget)widget=v;continue;}
        if(v->x==x && v->y==y && v->w==w && v->h==h && v->key==key &&
           v->r==r && v->px==px && (v->chart || v->align==align) && !!v->caption==!!str){
            widget=v;break;
        }
    }
    if(!widget){native_failed=true;return;}
    native_widget_t *v=widget;
    if(!v->obj){
        *v=(native_widget_t){.x=x,.y=y,.w=w,.h=h,.r=r,.px=px,.align=align,.key=key,.bg=bg,.fg=fg};
        const lv_font_t *f=app_font(px);
        if(h)v->obj=box(root,x,y,w,h,r,bg,255);
        if(str){
            if(h)v->caption=mid(v->obj,0,(h-f->line_height)/2,w,f,fg,str);
            else v->obj=v->caption=label(root,x,y,w,f,fg,
                align==2?LV_TEXT_ALIGN_RIGHT:align==1?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,str);
            lv_label_set_long_mode(v->caption,LV_LABEL_LONG_MODE_CLIP);
            lv_obj_set_height(v->caption,f->line_height+1);
        }
    }else{
        if(h && v->bg!=bg){lv_obj_set_style_bg_color(v->obj,col(bg),0);v->bg=bg;}
        if(str && v->fg!=fg){lv_obj_set_style_text_color(v->caption,col(fg),0);v->fg=fg;}
        if(str && strcmp(lv_label_get_text(v->caption),str))lv_label_set_text(v->caption,str);
    }
    v->seen=true;
    if(key==-1||key>0)hit(x,y,w,h,key==-1?GO_BACK:NATIVE_KEY,key);
}
static void app_box(int x,int y,int w,int h,int r,uint32_t bg)
{app_widget(x,y,w,h,r,0,bg,0,0,0,NULL);}
static void app_text(int x,int y,int w,int px,int align,uint32_t fg,const char *str)
{app_widget(x,y,w,0,0,0,0,fg,px,align,str?str:"");}
static void app_button(int x,int y,int w,int h,int r,int key,uint32_t bg,uint32_t fg,int px,const char *str)
{app_widget(x,y,w,h,r,key,bg,fg,px,1,str?str:"");}
#ifdef QG_HOST_PULSE
#include "pulse_graphs.inc"
#include "pulse_ui.inc"
#endif
static bool native_control_active(void)
{
#if defined(ESP_PLATFORM) && defined(QG_HOST_PULSE)
    return page==NATIVE && planned==QG_CONTROL_APP_ID && qg_native_control();
#elif defined(QG_CONTROL_PREVIEW)
    return page==NATIVE && planned==QG_CONTROL_APP_ID;
#else
    return false;
#endif
}
#if defined(QG_HOST_PULSE) || defined(QG_CONTROL_PREVIEW)
static void control_app_render(int key);
#endif
static void native_render(int key)
{
#if defined(QG_HOST_PULSE) || defined(QG_CONTROL_PREVIEW)
    if(native_control_active()){control_app_render(key);return;}
#endif
    target_count=native_targets;
    native_failed=false;
#ifdef QG_HOST_PULSE
    bool ext=qg_native_pulse();
    if(ext){
        if(key>0||pulse_erase){pulse_clear_widgets();pulse_erase=false;}
        pulse_time();
        if(pulse_panel){
            pulse_clear_widgets();
            pulse_connection(key);
            if(pulse_panel)return;
            key=0;
        }
    }
#endif
    for(int i=0;i<WIDGET_LIMIT;i++)widgets[i].seen=false;
    qg_sdk_t api={QG_ABI,W,H-44,key,saved_native[planned],app_box,app_text,app_button,snprintf,app_result,
#ifdef QG_HOST_SERVICES
        qg_services_api(&sys,net.connected,net.rssi,land()),
#endif
#ifdef QG_HOST_PULSE
        ext?&pulse:NULL,
#endif
#if defined(QG_HOST_PULSE) || defined(QG_CONTROL_PREVIEW)
        NULL
#endif
    };
#ifdef QG_NATIVE_TEST
    if(run_builtin)qg_app(&api);
    else
#endif
    if(!qg_native_call(&api))native_failed=true;
#ifdef QG_HOST_PULSE
    if(ext&&pulse_panel){pulse_clear_widgets();pulse_connection(0);return;}
#endif
    for(int i=0;i<WIDGET_LIMIT;i++)if(widgets[i].obj && !widgets[i].seen){
        lv_obj_delete(widgets[i].obj);
        widgets[i]=(native_widget_t){0};
    }
    if(native_failed){go(HOME);message("应用绘制失败");}
}
void ui_launch_result(app_id_t id,bool ok)
{
    bool waiting=id && id==pending_native;
    pending_native=0;
    if(!waiting || !ok){
        if(ok)qg_native_unload();
        if(waiting)message("启动失败，请检查卡内原包");
        return;
    }
    if(!saved_native[id])saved_native[id]=calloc(1,QG_STATE_BYTES);
    if(!saved_native[id] || !shell_open(s,id)){
        qg_native_unload();native_forget(id);message("应用无法启动");return;
    }
    if(page==HOME||page==LIBRARY||page==MANAGE)origin=page;
    planned=id;
#ifdef QG_HOST_PULSE
    if(qg_native_pulse())pulse_init_page();
#endif
#ifdef QG_HOST_SERVICES
    qg_services_open(id);
#endif
    go(NATIVE);
}
static void launch_native(app_id_t id)
{
    if(!sys.sd_ok){message("请先挂载 TF 卡");return;}
    if(!sys.sd_checked || pending_native){message("存储忙，请稍后重试");return;}
    if(!(qg_available.mask&QG_APP_BIT(id)) ||
       memcmp(&qg_installed.item[id],&qg_available.item[id],sizeof(qg_package_t))){
        message("请检查安装包并刷新应用库");return;
    }
    pending_native=id;
#ifdef QG_NATIVE_TEST
    if(run_builtin){ui_launch_result(id,true);return;}
#endif
    if(!qg_launch_request(id)){pending_native=0;message("存储忙，请稍后重试");}
}

#ifndef ESP_PLATFORM
const char *ui_native_value(void){return native_value;}
#endif
