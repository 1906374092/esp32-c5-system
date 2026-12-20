// No filesystem calls from LVGL. The storage worker publishes a bounded snapshot.
static page_t market_parent;
static bool catalog_tab, market_busy, quick_confirm;
static int market_offset, market_pages, card_index;
static const qg_package_t *package_for(app_id_t id)
{
    return shell_installed(s,id)?&qg_installed.item[id]:&qg_available.item[id];
}
static void market_open(void)
{
    market_parent=page==LIBRARY?LIBRARY:page==SETTINGS?SETTINGS:EXTRA;
    market_offset=0;
    catalog_tab=false;
    go(MANAGE);
}
static void market(void)
{
    int page_size=land()?6:5, w=land()?222:288, columns=land()?2:1;
    app_id_t ids[SHELL_MAX_APPS];
    int n=0;
    uint32_t uninstalled=qg_available.mask & ~s->prefs.known_mask;
    uint32_t shown=catalog_tab?uninstalled:s->prefs.known_mask;
    for(int id=1;id<=SHELL_MAX_APPS;id++)if(shown&QG_APP_BIT(id))ids[n++]=id;
    market_pages=(n+page_size-1)/page_size;
    market_offset=clamp(market_offset,0,market_pages?market_pages-1:0);
    mid(root,6,7,40,F24,WHITE,"‹");
    hit(0,1,49,47,GO_BACK,0);
    left(root,51,13,92,F18,WHITE,"应用库");
    int x=land()?148:16, y=land()?7:54, bw=land()?120:140;
    char buf[92];
    for(int i=0;i<2;i++){
        snprintf(buf,sizeof buf,"%s  %d",i?"可安装":"已安装",
                 __builtin_popcount(i?uninstalled:s->prefs.known_mask));
        button(x+i*(bw+8),y,bw,36,buf,STORE_TAB,i,catalog_tab==i);
    }
    mid(root,W-65,15,53,LV_FONT_DEFAULT,TEAL,LV_SYMBOL_REFRESH);
    hit(W-66,2,55,44,STORE_REFRESH,0);
    int start=land()?54:101, step=land()?62:59;
    if(!n)info_box(!sys.sd_ok?"请先挂载 TF 卡":"没有待安装的应用",
        !sys.sd_ok?"打开独立应用需要 TF 卡":qg_available.rejected?"有应用包未通过检查":"可通过 TF 卡添加应用");
    for(int j=0;j<page_size && market_offset*page_size+j<n;j++){
        app_id_t id=ids[market_offset*page_size+j];
        int xx=16+(j%columns)*(w+6),yy=start+j/columns*step;
        lv_obj_t *row=box(root,xx,yy,w,step-5,14,PANEL,255);
        icon(row,5,(step-55)/2,id);
        lv_obj_t *pic=lv_obj_get_child(row,-1);
        if(lv_obj_check_type(pic,&lv_image_class))lv_image_set_scale(pic,204);
        bool hidden=shell_hidden(s,id),native=package_for(id)->route==QG_NATIVE_ROUTE;
        bool shortcut=native&&!catalog_tab&&id!=APP_SETTINGS;
        const char *tag=hidden?"已隐藏":native?"独立应用":id==APP_SETTINGS?"系统应用":
            id>=QG_FIRST_CARD?"卡片轻应用":catalog_tab?"原生应用":shell_slot(s,id)>=0?"在首页":"已安装";
        int bx=w-(shortcut?100:64),tw=bx-62;
        lv_obj_t *name=left(row,58,6,tw,land()&&shortcut?F14:F18,WHITE,app_title(id));
        lv_label_set_long_mode(name,LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(name,23);
        left(row,58,30,tw,F14,DIM,tag);
        hit(xx,yy,w,step-5,EDIT,id);
        const char *action=catalog_tab?"安装":hidden?"恢复":"打开";
        lv_obj_t *launch=button(xx+bx,yy+(step-39)/2,shortcut?51:56,34,action,STORE_QUICK,id,catalog_tab);
        if(!catalog_tab)lv_obj_set_style_text_color(lv_obj_get_child(launch,0),col(TEAL),0);
        if(shortcut){
            mid(row,w-46,(step-5-(LV_FONT_DEFAULT)->line_height)/2,44,LV_FONT_DEFAULT,CORAL,LV_SYMBOL_TRASH);
            hit(xx+w-46,yy+(step-49)/2,44,44,STORE_CONFIRM,id);
        }
    }
    y=H-79;
    if(market_pages>1){
        button(16,y,57,32,"‹",STORE_PAGE,-1,false);
        button(W-73,y,57,32,"›",STORE_PAGE,1,false);
    }
    const char *status=market_busy?"处理中":!sys.sd_checked?"正在读取":!sys.sd_ok?"TF 未挂载":qg_available.rejected?"有包异常":"TF 已就绪";
    if(market_pages>1)snprintf(buf,sizeof buf,"%s    %d / %d",status,market_offset+1,market_pages);
    else snprintf(buf,sizeof buf,"%s",status);
    mid(root,66,y+8,W-132,F14,sys.sd_ok&&!qg_available.rejected?DIM:CORAL,buf);
    navigation_bar();
}
static void detail(void)
{
    int y=land()?61:95;
    bool installed=shell_installed(s,selected);
    const qg_package_t *p=package_for(selected);
    int x=land()?96:22,w=W-2*x;
    box(root,x-6,y-6,w+12,68,16,PANEL,255);
    icon(root,x+3,y+3,selected);
    line(x+64,y+5,w-68,F18,WHITE,app_title(selected),false);
    line(x+64,y+31,w-68,F14,DIM,selected==APP_SETTINGS?"系统应用 · 不可卸载":p->description,false);
    if(selected==APP_SETTINGS){
        mid(root,0,y+101,W,F18,DIM,"设置固定在首页");
        return;
    }
    bool hidden=shell_hidden(s,selected);
    int slot=shell_slot(s,selected);
    int top=land()?168:224;
    if(!installed){
        mid(root,8,y+76,W-16,F14,TEAL,p->route==QG_NATIVE_ROUTE?"TF 卡 · 独立应用":selected>=QG_FIRST_CARD?"TF 卡 · 轻应用":"TF 卡 · 原生应用");
        button(x,top,w,46,market_busy?"正在安装":"安装到设备",STORE_EXEC,1,true);
        mid(root,8,top+61,W-16,F14,DIM,"安装后可在全部应用中打开");
        return;
    }
    mid(root,8,y+76,W-16,F14,TEAL,hidden?"已安装 · 已隐藏":slot>=0?"已安装 · 在首页":"已安装");
    int a=(w-10)/2;
    if(hidden)button(x,top,w,44,"恢复显示",HIDE,0,true);
    else{
        button(x,top,a,44,slot>=0?"调整位置":"放到首页",PIN,0,true);
        button(x+a+10,top,a,44,"隐藏图标",HIDE,1,false);
    }
    if(slot>=0)button(x,top+53,a,44,"移出首页",UNPIN,0,false);
    int rx=slot>=0?x+a+10:x, rw=slot>=0?a:w;
    lv_obj_t *remove=button(rx,top+53,rw,44,"卸载应用",STORE_CONFIRM,0,false);
    lv_obj_set_style_text_color(lv_obj_get_child(remove,0),col(CORAL),0);
}
static void confirm_remove(void)
{
    char question[72];
    snprintf(question,sizeof question,"卸载「%s」？",app_title(selected));
    info_box(question,"关闭任务，保留个人数据和卡内安装包");
    button(16,H-86,(W-40)/2,42,"取消",GO_BACK,0,false);
    lv_obj_t *un=button((W+8)/2,H-86,(W-40)/2,42,market_busy?"处理中":"确认卸载",STORE_EXEC,0,false);
    lv_obj_set_style_text_color(lv_obj_get_child(un,0),col(CORAL),0);
}
static void read_card(void)
{
    const qg_package_t *p=&qg_installed.item[planned];
    card_index=clamp(card_index,0,p->count-1);
    int y=land()?60:90,h=H-y-103;
    box(root,17,y,W-34,h,21,PANEL,255);
    line(35,y+17,W-70,F14,TEAL,p->description,false);
    lv_point_t size;
    lv_text_get_size(&size,p->pages[card_index],F18,0,4,W-70,LV_TEXT_FLAG_NONE);
    bool compact=size.y>h-58;
    lv_obj_t *body=left(root,35,y+49,W-70,compact?F14:F18,WHITE,p->pages[card_index]);
    lv_obj_set_style_text_line_space(body,compact?2:4,0);
    button(16,H-86,93,42,"上一页",CARD_STEP,-1,false);
    button(W-109,H-86,93,42,"下一页",CARD_STEP,1,true);
    char counter[24];snprintf(counter,sizeof counter,"%d / %d",card_index+1,p->count);
    mid(root,105,H-75,W-210,F14,DIM,counter);
}
static void begin_deploy(bool install)
{
    if(!sys.sd_ok){message("请先挂载 TF 卡");return;}
    if(!(qg_available.mask&QG_APP_BIT(selected))){message("请检查卡内安装包并刷新");return;}
    if(!install && memcmp(&qg_installed.item[selected],&qg_available.item[selected],sizeof(qg_package_t))){
        message("卡内版本不同，请保留原包");return;
    }
    if(!install && (selected==APP_CAMERA||selected==APP_PHOTOS) && media.busy){
        message("请等待照片处理完成");return;
    }
    market_busy=true;
    if(!qg_market_request(selected,install)){market_busy=false;message("存储忙，请稍后重试");return;}
    draw();
}
void ui_market_result(app_id_t id,bool install,bool ok)
{
    market_busy=false;
    if(!id){market_offset=0;message(ok?"应用库已刷新":"请检查 TF 卡和安装包");return;}
    if(!ok){message("操作失败，请检查安装包和存储");return;}
    if(!install){
        if(id==APP_MUSIC)qg_audio_command(QG_MUSIC_STOP,1);
        else end_task(id);
        memset(&qg_installed.item[id],0,sizeof(qg_package_t));
        qg_installed.mask&=~QG_APP_BIT(id);
    }else{
        qg_installed.item[id]=qg_available.item[id];
        qg_installed.mask|=QG_APP_BIT(id);
    }
    discard_desktops();
    shell_deploy(s,id,install);
    if(id==APP_WEATHER)qg_weather_enable(install);
    if(id==APP_PHOTOS || id==APP_CAMERA)
        qg_media_enable(shell_installed(s,APP_CAMERA)||shell_installed(s,APP_PHOTOS));
    selected=id;market_offset=0;
    if(install){
        catalog_tab=false;edit_origin=MANAGE;
        go(DETAIL);
    }else{
        if(edit_origin!=MANAGE)market_parent=edit_origin==LIBRARY?LIBRARY:HOME;
        catalog_tab=true;
        go(MANAGE);
    }
}
static void store_quick(app_id_t id)
{
    if(!shell_installed(s,id)){selected=id;edit_origin=MANAGE;begin_deploy(true);}
    else if(shell_hidden(s,id)){if(shell_hide(s,id,false))draw();}
    else open_app(id);
}
