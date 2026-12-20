#include "button_prefs.h"
#include "qg_buttons.h"
#ifdef ESP_PLATFORM
#include "board.h"
#include "nvs.h"
#endif

enum { BP_MAIN, BP_ACTION, BP_APPS, BP_OPTIONS, BP_TEST, BP_RESET };
enum {
    BP_BACK=1, BP_MORE, BP_TRY, BP_CONTEXT, BP_DEFAULTS, BP_RESTORE, BP_CLEAR,
    BP_PREV, BP_NEXT, BP_PICK_APP, BP_SINGLE_RESET,
    BP_EDIT=20, BP_TIME=30, BP_BIND=50
};
static button_prefs_t bp;
static int bp_view,bp_slot,bp_page;
static unsigned bp_counts[BTN_COUNT];
static lv_obj_t *bp_latest,*bp_values[BTN_COUNT];
static int bp_last;
static const char *const bp_gestures[]={"PWR  单击","PWR  双击","BOOT  单击","BOOT  双击","BOOT  长按"};
static const char *const bp_modes[]={"亮屏 / 熄屏","智能待机","返回桌面","最近任务","唤起小智"};
static const char *const bp_titles[]={"实体按键","选择动作","打开应用","按键偏好","按键测试","恢复默认"};
static const char *const bp_times[]={"0.4 秒","0.6 秒","0.8 秒","1 秒"};

static int bp_index(qg_button_event_t event)
{
    switch(event){
        case QG_BTN_PWR_CLICK:return 0;
        case QG_BTN_PWR_DOUBLE:return 1;
        case QG_BTN_BOOT_CLICK:return 2;
        case QG_BTN_BOOT_DOUBLE:return 3;
        case QG_BTN_BOOT_LONG:return 4;
        default:return -1;
    }
}
static int buttons_binding(qg_button_event_t event){return button_bound_action(&bp,bp_index(event));}
static bool buttons_context_enabled(void){return bp.context!=0;}
static const char *buttons_page_name(void)
{
    static const char *const names[]={"buttons","button-action","button-app","button-options","button-test","button-reset"};
    return names[bp_view];
}
static const char *bp_name(int binding)
{
    if(button_is_app(binding))return shell_installed(s,binding)?app_title(binding):"应用已卸载";
    return binding>=BTN_SCREEN && binding<=BTN_VOICE?bp_modes[binding-BTN_SCREEN]:"不执行";
}
static void buttons_init(void)
{
    bp=button_defaults;
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if(nvs_open_from_partition("qg_prefs","qiguang",NVS_READONLY,&h)==ESP_OK){
        button_prefs_t saved;
        size_t len=sizeof saved;
        if(nvs_get_blob(h,"buttons",&saved,&len)==ESP_OK && len==sizeof saved && button_prefs_valid(&saved))bp=saved;
        nvs_close(h);
    }
    board_button_hold_ms(button_durations[bp.hold_index]);
#endif
}
static bool bp_save(button_prefs_t next)
{
    if(!button_prefs_valid(&next))return false;
    if(!memcmp(&bp,&next,sizeof bp))return true;
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if(nvs_open_from_partition("qg_prefs","qiguang",NVS_READWRITE,&h)!=ESP_OK)return false;
    bool ok=nvs_set_blob(h,"buttons",&next,sizeof next)==ESP_OK && nvs_commit(h)==ESP_OK;
    nvs_close(h);
    if(!ok)return false;
    if(next.hold_index!=bp.hold_index)board_button_hold_ms(button_durations[next.hold_index]);
#endif
    bp=next;
    return true;
}
static void bp_to(int v){bp_view=v;notice=NULL;draw();}
static void buttons_open(void){bp_view=BP_MAIN;go(BUTTONS);}
static void buttons_back(void)
{
    if(bp_view==BP_MAIN){enter(HUB);return;}
    bp_to(bp_view==BP_APPS?BP_ACTION:bp_view==BP_RESET?BP_OPTIONS:BP_MAIN);
}

static void bp_icon_button(int x,int glyph,int action)
{
    sd_icon(root,x+10,14,glyph,WHITE);
    hit(x,3,44,46,BUTTON_ACT,action);
}
static void bp_header(void)
{
    bp_icon_button(4,SD_LEFT,BP_BACK);
    sd_text(root,50,15,W-194,F18,WHITE,bp_view==BP_ACTION?bp_gestures[bp_slot]:bp_titles[bp_view]);
    if(bp_view==BP_MAIN){
        button(W-134,10,70,33,"测试",BUTTON_ACT,BP_TRY,false);
        bp_icon_button(W-52,SD_GEAR,BP_MORE);
    }else if(bp_view==BP_TEST)button(W-89,10,76,33,"清零",BUTTON_ACT,BP_CLEAR,false);
}
static void bp_group(bool boot)
{
    int w=land()?(W-36)/2:W-24,h=land()?H-66:(H-78)/2;
    int x=12+(land()&&boot?w+12:0), y=54+(!land()&&boot?h+12:0);
    int tint=boot?SD_MINT:SD_GOLD,head=land()?56:44,step=(h-head)/3;
    lv_obj_t *p=box(root,x,y,w,h,18,PANEL,255);
    sd_icon(p,13,(head-24)/2,boot?SD_COMMAND:SD_BOLT,tint);
    left(p,43,(head-F18->line_height)/2,w-52,F18,tint,boot?"BOOT":"PWR");
    for(int i=0;i<3;i++){
        int slot=boot?2+i:i,top=head+i*step,cy=top+step/2;
        bool fixed=!boot&&i==2;
        box(p,14,top,w-28,1,0,SOFT,255);
        left(p,15,cy-9,42,F14,DIM,i==0?"单击":i==1?"双击":"长按");
        sd_text(p,64,cy-9,w-102,F14,fixed?DIM:WHITE,fixed?"硬件关机":bp_name(bp.bindings[slot]));
        sd_icon(p,w-35,cy-12,fixed?SD_LOCK:SD_RIGHT,fixed?DIM:tint);
        if(!fixed)hit(x,y+top,w,step,BUTTON_ACT,BP_EDIT+slot);
    }
}
static int bp_apps(app_id_t list[SHELL_MAX_APPS])
{
    int n=0;
    for(int i=1;i<=SHELL_MAX_APPS;i++)if(shell_installed(s,i))list[n++]=i;
    return n;
}
static void bp_picker(bool apps)
{
    static const int action[]={BTN_SCREEN,BTN_STANDBY,BTN_HOME,BTN_RECENTS,BTN_VOICE,BTN_OFF};
    static const int glyph[]={SD_MONITOR,SD_DAWN,SD_HOME,SD_RECENT,SD_MIC,SD_CLOSE,SD_GRID,SD_TURN};
    static const int tint[]={SD_BLUE,SD_GOLD,SD_MINT,SD_PURPLE,SD_PINK,DIM,SD_BLUE,DIM};
    app_id_t installed[SHELL_MAX_APPS];
    int count=apps?bp_apps(installed):8,cols=land()?4:2,cw=(W-16)/cols,ch=(H-58)/(8/cols);
    if(apps){
        int pages=count?(count+7)/8:1;
        bp_page=clamp(bp_page,0,pages-1);
        if(bp_page)bp_icon_button(W-138,SD_LEFT,BP_PREV);
        if(bp_page+1<pages)bp_icon_button(W-50,SD_RIGHT,BP_NEXT);
        char txt[32];snprintf(txt,sizeof txt,"%d / %d",bp_page+1,pages);
        mid(root,W-95,18,46,F14,TEAL,txt);
    }
    for(int i=0;i<8;i++){
        int j=(apps?bp_page*8:0)+i;
        if(j>=count)break;
        int v=apps?installed[j]:i<6?action[i]:-1;
        int x=12+(i%cols)*cw,y=54+(i/cols)*ch;
        bool selected=bp.bindings[bp_slot]==v || (!apps&&i==6&&button_is_app(bp.bindings[bp_slot]));
        int key=v>=0?BP_BIND+v:i==6?BP_PICK_APP:BP_SINGLE_RESET;
        int w=cw-8,h=ch-8;
        lv_obj_t *p=box(root,x,y,w,h,17,selected?0x1E4758:PANEL,255);
        if(selected)sd_icon(p,w-30,5,SD_CHECK,SD_MINT);
        if(apps)icon(p,(w-50)/2,(h-77)/2,v);
        else sd_icon(p,(w-24)/2,(h-54)/2,glyph[i],tint[i]);
        const char *name=v>=0?bp_name(v):i==6?"打开应用":"恢复默认";
        lv_obj_t *label=sd_text(p,4,apps?(h+34)/2:(h+13)/2,w-8,F14,selected?SD_MINT:WHITE,name);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
        hit(x,y,w,h,BUTTON_ACT,key);
    }
}
static void bp_options(void)
{
    int h=land()?80:110, w=W-24, y=54;
    lv_obj_t *p=box(root,12,y,w,h,17,PANEL,255);
    sd_text(p,14,h/2-22,w-71,F18,WHITE,"应用内快捷操作");
    sd_text(p,14,h/2+5,w-71,F14,DIM,"优先使用应用的 BOOT 单击操作");
    box(p,w-56,h/2-12,42,24,12,bp.context?0x28A78F:SOFT,255);
    box(p,w-(bp.context?37:53),h/2-9,18,18,9,WHITE,255);
    hit(12,y,w,h,BUTTON_ACT,BP_CONTEXT);
    y+=h+11;
    int h2=land()?91:129;
    p=box(root,12,y,w,h2,17,PANEL,255);
    left(p,14,land()?10:19,w-28,F14,TEAL,"BOOT 长按时间");
    int dx=(w-16)/4;
    for(int i=0;i<4;i++){
        int top=land()?34:59;
        button(22+i*dx,y+top,dx-4,44,bp_times[i],BUTTON_ACT,BP_TIME+i,i==bp.hold_index);
    }
    button(12,H-63,w,48,"恢复默认设置",BUTTON_ACT,BP_DEFAULTS,false);
}
static void bp_test(void)
{
    int w=W-24,h=land()?77:104;
    lv_obj_t *p=box(root,12,54,w,h,17,0x194353,255);
    sd_icon(p,15,h/2-12,SD_ACTIVITY,SD_MINT);
    bp_latest=sd_text(p,49,h/2-25,w-64,F18,SD_MINT,bp_last<0?"请按 PWR 或 BOOT":bp_gestures[bp_last]);
    sd_text(p,49,h/2+4,w-57,F14,WHITE,"仅记录按键，请勿长按电源键");
    int y=54+h+10,step=(H-y-10)/(land()?3:5);
    for(int i=0;i<BTN_COUNT;i++){
        int col=land()&&i>=2?1:0;
        int x=12+col*W/2,top=y+(col?i-2:i)*step,width=land()?W/2-20:w;
        lv_obj_t *r=box(root,x,top,width,step-5,14,PANEL,255);
        left(r,13,(step-5-F14->line_height)/2,width-93,F14,WHITE,bp_gestures[i]);
        char value[18];snprintf(value,sizeof value,"%u",bp_counts[i]);
        bp_values[i]=mid(r,width-78,(step-5-F18->line_height)/2,73,F18,i==bp_last?SD_MINT:DIM,value);
    }
}
static void bp_reset(void)
{
    int w=W-32,h=land()?164:211;
    lv_obj_t *p=box(root,16,57,w,h,20,PANEL,255);
    sd_icon(p,w/2-12,h/2-53,SD_TURN,SD_GOLD);
    mid(p,9,h/2-13,w-18,F18,WHITE,"恢复所有按键设置？");
    mid(p,12,h/2+22,w-24,F14,DIM,"按键动作、长按时间和应用快捷操作将恢复默认。");
    int bw=(W-42)/2;
    button(16,H-77,bw,53,"取消",BUTTON_ACT,BP_BACK,false);
    button(W-16-bw,H-77,bw,53,"恢复默认",BUTTON_ACT,BP_RESTORE,true);
}
static void buttons_draw(void)
{
    bp_header();
    switch(bp_view){
    case BP_MAIN:bp_group(false);bp_group(true);break;
    case BP_ACTION:bp_picker(false);break;
    case BP_APPS:bp_picker(true);break;
    case BP_OPTIONS:bp_options();break;
    case BP_TEST:bp_test();break;
    case BP_RESET:bp_reset();break;
    }
}
static bool buttons_test_event(qg_button_event_t event)
{
    if(page!=BUTTONS || bp_view!=BP_TEST)return false;
    int index=bp_index(event);
    if(index>=0){
        // Repaint only the changed counter and heading on rapid taps.
        if(bp_last!=index){
            if(bp_last>=0)lv_obj_set_style_text_color(bp_values[bp_last],col(DIM),0);
            bp_last=index;
            lv_obj_set_style_text_color(bp_values[index],col(SD_MINT),0);
            lv_label_set_text(bp_latest,bp_gestures[index]);
        }
        if(bp_counts[index]<99999)++bp_counts[index];
        lv_label_set_text_fmt(bp_values[index],"%u",bp_counts[index]);
    }
    return true;
}
static void buttons_action(int arg)
{
    button_prefs_t next=bp;
    int dest=BP_MAIN;
    if(arg==BP_BACK){buttons_back();return;}
    if(arg==BP_MORE){bp_to(BP_OPTIONS);return;}
    if(arg==BP_TRY || arg==BP_CLEAR){memset(bp_counts,0,sizeof bp_counts);bp_last=-1;bp_to(BP_TEST);return;}
    if(arg==BP_DEFAULTS){bp_to(BP_RESET);return;}
    if(arg==BP_PICK_APP){bp_page=0;bp_to(BP_APPS);return;}
    if(arg==BP_PREV || arg==BP_NEXT){bp_page+=arg==BP_NEXT?1:-1;draw();return;}
    if(arg>=BP_EDIT && arg<BP_EDIT+BTN_COUNT){bp_slot=arg-BP_EDIT;bp_to(BP_ACTION);return;}
    if(arg==BP_RESTORE)next=button_defaults;
    else if(arg==BP_CONTEXT){next.context^=1;dest=BP_OPTIONS;}
    else if(arg>=BP_TIME && arg<BP_TIME+4){next.hold_index=arg-BP_TIME;dest=BP_OPTIONS;}
    else if(arg==BP_SINGLE_RESET)next.bindings[bp_slot]=button_defaults.bindings[bp_slot];
    else if(arg>=BP_BIND && arg<=BP_BIND+BTN_VOICE){
        int v=arg-BP_BIND;
        if(button_is_app(v) && !shell_installed(s,v)){message("应用已卸载");return;}
        next.bindings[bp_slot]=v;
    }else return;
    if(!bp_save(next)){message("按键设置保存失败");return;}
    bp_to(dest);
}
