// Explicit USB commands only. Neither commands nor packages exist in release images.
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>
extern const uint8_t control_start[] asm("_binary_15_qapp_start"),control_end[] asm("_binary_15_qapp_end");
extern const uint8_t mac_start[] asm("_binary_13_qapp_start"),mac_end[] asm("_binary_13_qapp_end");
extern const uint8_t codex_start[] asm("_binary_14_qapp_start"),codex_end[] asm("_binary_14_qapp_end");
extern void pulse_test_open(int id),pulse_test_exit(void);
extern const char *pulse_test_result(void);
extern unsigned qg_test_packets(void);
static bool pulse_install(unsigned id,const uint8_t *start,const uint8_t *end)
{
    const char *tmp="/sdcard/QGApps/V1/pulse.tmp";
    if(!have_nvs || qg_wire_locked() || !board_sd_ready())return false;
    if(qg_installed.mask&QG_APP_BIT(id)){
        char path[115];
        if(!qg_native_path(path,sizeof path,QG_TF_BASE,id))return false;
        FILE *f=fopen(path,"rb");if(!f)return false;
        uint8_t block[256];bool ok=true;
        for(const uint8_t *p=start;p<end;p+=sizeof block){
            size_t n=end-p;if(n>sizeof block)n=sizeof block;
            if(fread(block,1,n,f)!=n||memcmp(block,p,n)){ok=false;break;}
        }
        ok=ok&&fgetc(f)==EOF&&!ferror(f);
        fclose(f);
        return ok&&qg_package_check(QG_TF_BASE,id,&qg_installed.item[id]);
    }
    if(qg_available.mask&QG_APP_BIT(id))return false;
    const char *ext[]={"qapp","qga","qbak","qprev","qnext"};
    for(unsigned i=0;i<5;i++){
        struct stat st;char path[100];
        snprintf(path,sizeof path,QG_TF_BASE "/QGApps/V1/%02u.%s",id,ext[i]);
        if(!stat(path,&st)||errno!=ENOENT)return false;
    }
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);if(fd<0)return false;
    bool ok=write(fd,start,end-start)==end-start;
    if(close(fd))ok=false;
    qg_package_t pkg;
    bool update=false;
    ok=ok&&!qg_deploy_upload(QG_TF_BASE,tmp,&qg_installed,&pkg,&update)&&!update&&pkg.id==id;
    unlink(tmp);
    if(!ok||qg_deploy_action(QG_TF_BASE,"install",id,1,&qg_installed,qg_wire_commit,&pkg))return false;
    ui_wire_apply(id,&pkg,true);
    qg_available.item[id]=indexed.item[id]=pkg;
    indexed.mask|=QG_APP_BIT(id);qg_available.mask|=QG_APP_BIT(id);
    return qg_package_check(QG_TF_BASE,id,&pkg);
}
static bool pulse_launch(unsigned id)
{
    pulse_test_exit();
    char path[115];
    if(!shell_installed(&model,id)||!qg_native_path(path,sizeof path,QG_TF_BASE,id))return false;
    int64_t tick=esp_timer_get_time();
    if(!qg_native_load(path,id,qg_installed.item[id].native.digest))return false;
    pulse_test_open(id);
    lv_refr_now(display);
    bool ok=!strcmp(ui_page(),"native");
    ESP_LOGI("pulse","launch=%u time_us=%u span=%u result=%s ok=%d",id,
         (unsigned)(esp_timer_get_time()-tick),(unsigned)qg_native_span(),pulse_test_result(),ok);
    return ok;
}
static void pulse_test_tick(void)
{
    static int64_t allow_until;
    int cmd=qg_link_test_cmd();
    if(allow_until>millis()&&qg_link_pending()){
        allow_until=0;
        qg_link_action(LINK_APPROVE);
    }
    if(!cmd)return;
    bool ok=true;
    if(cmd>=30&&cmd<=45)ok=sd_test_command(cmd);
    else if(cmd==46)ok=pulse_install(APP_MAC_CONTROL,control_start,control_end);
    else if(cmd==47)ok=pulse_launch(APP_MAC_CONTROL)&&!strcmp(pulse_test_result(),"CONTROL");
    else if(cmd==48){
        extern bool ui_buttons_probe(void);
        pulse_test_exit();
        ok=ui_buttons_probe();
        ui_button(QG_BTN_PWR_CLICK,millis());
        int off=board_pwm_test();
        ui_button(QG_BTN_BOOT_CLICK,millis());
        int on=board_pwm_test();
        ui_button(QG_BTN_PWR_DOUBLE,millis());
        ok=ok&&off==0&&on>0&&!strcmp(ui_page(),"standby");
        ui_button(QG_BTN_BOOT_CLICK,millis());
        ok=ok&&!strcmp(ui_page(),"standby");
        ui_button(QG_BTN_PWR_DOUBLE,millis());
        ok=ok&&!strcmp(ui_page(),"home");
        ESP_LOGI("pulse","gestures=%d off=%d on=%d",ok,off,on);
    }
    else if(cmd==1)allow_until=millis()+28000;
    else if(cmd==2&&qg_link_paired()&&!qg_link_wifi())qg_link_action(LINK_TOGGLE);
    else if(cmd==3){
        bool a=pulse_install(13,mac_start,mac_end);
        bool b=pulse_install(14,codex_start,codex_end);
        ok=a&&b;
        ESP_LOGI("pulse","installed mac=%d codex=%d",a,b);
    }else if(cmd>=11&&cmd<=14)ok=pulse_launch(cmd);
    else if(cmd==10)pulse_test_exit();
    else if(cmd==20){
        pulse_test_exit();model.recent_count=0;
        unsigned start=qg_test_packets();
        render_benchmark();
        ESP_LOGI("pulse","render packets=%u",qg_test_packets()-start);
    }else if(cmd==21 || cmd==22){
        int xs[2][4]={{103,343,343,343},{93,111,354,176}};
        int ys[2][4]={{151,88,161,242},{105,235,235,25}};
        int k=cmd-21;
        for(int i=0;i<4;i++){
            unsigned t=render_tap(xs[k][i],ys[k][i]);
            ESP_LOGI("pulse","tap=%d duration=%u result=%s",i,t,pulse_test_result());
            if(!k || i<2)render_tap(30,25);
        }
        ok=!strcmp(ui_page(),"native");
    }else if(cmd==23){
        ok=pulse_launch(13);
        if(ok){model.prefs.landscape=0;ok=rotate(false);pulse_test_exit();ok=pulse_launch(13)&&ok;}
        if(ok)ok=pulse_launch(14);
        model.prefs.landscape=1;rotate(true);pulse_test_exit();
    }else if(cmd==24&&qg_link_wifi())qg_link_action(LINK_TOGGLE);
    else if(cmd!=9&&cmd!=2)ok=false;
    ESP_LOGI("pulse","cmd=%d ok=%d page=%s state=%s pair=%d lan=%d accepted=%u stack=%u heap=%d errors=%u",
        cmd,ok,ui_page(),pulse_test_result(),qg_link_paired(),qg_link_wifi(),qg_test_packets(),
        (unsigned)uxTaskGetStackHighWaterMark(NULL),heap_caps_check_integrity_all(false),(unsigned)flush_errors);
}
