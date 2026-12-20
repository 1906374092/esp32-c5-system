// One transparent LVGL object per plot. Its event data has host lifetime.
static uint32_t speed_history[30],cpu_history[60];
// A timestamp can change every second while the plotted samples stay fixed.
// Compare once per chart, not per LCD strip. Retain only numbers, never an
// LVGL object or a pointer into a package that may be unloaded and relaunched.
static EXT_RAM_BSS_ATTR uint32_t last_speed[30],last_cpu[60];
static int curve_revision(int kind)
{
    static uint16_t revision[2];
    int cpu=kind==QG_CPU_CHART;
    const uint32_t *samples=cpu?cpu_history:speed_history;
    uint32_t *saved=cpu?last_cpu:last_speed;
    size_t bytes=cpu?sizeof cpu_history:sizeof speed_history;
    if(memcmp(samples,saved,bytes)){
        memcpy(saved,samples,bytes);
        ++revision[cpu];
    }
    return revision[cpu];
}
static void graph_line(lv_layer_t *layer,int x,int y,int xx,int yy,int width,uint32_t color,int opacity)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1=(lv_point_precise_t){x,y};d.p2=(lv_point_precise_t){xx,yy};
    d.color=col(color);d.width=width;d.opa=opacity;
    d.round_start=d.round_end=width>1;
    lv_draw_line(layer,&d);
}
static void pulse_paint(lv_event_t *e)
{
    native_widget_t *v=lv_event_get_user_data(e);
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_area_t a;lv_obj_get_coords(v->obj,&a);
    int x=a.x1,y=a.y1,w=v->w,h=v->h,kind=-10-v->key,value=v->align;
    uint32_t c=v->fg;
#define SEG(x1,y1,x2,y2,t,ink) graph_line(layer,x+(x1),y+(y1),x+(x2),y+(y2),t,ink,255)
    if(kind==QG_SPEED_CHART || kind==QG_CPU_CHART){
        const uint32_t *p=kind==QG_SPEED_CHART?speed_history:cpu_history;
        int n=kind==QG_SPEED_CHART?30:60;
        uint32_t peak=100;
        if(n==30){
            for(int i=0;i<n;++i)if(p[i]!=QG_UNKNOWN && p[i]>peak)peak=p[i];
            peak+=peak/6;
        }
        for(int i=1;i<=3;i++)graph_line(layer,x+3,y+h*i/4,x+w-3,y+h*i/4,1,0xAFD8E9,42);
        int last=-1,py=0;
        for(int i=0;i<n;i++){
            if(p[i]==QG_UNKNOWN){last=-1;continue;}
            int xx=5+(w-10)*i/(n-1),yy=h-6-(int)((uint64_t)p[i]*(h-12)/peak);
            if(last>=0){
                graph_line(layer,x+xx,y+yy,x+xx,y+h-5,1,c,58);
                SEG(last,py,xx,yy,n==30?3:2,c);
            }
            if(i==n-1)SEG(xx-1,yy,xx+1,yy,6,c);
            last=xx;py=yy;
        }
    }else if(kind==QG_CPU_DIAL){
        int cx=w/2,cy=h*60/100,r=(w<h*5/4?w:h*5/4)/2-8;
        for(int i=0;i<41;i++){
            int d=(143+254*i/40)%360;
            int si=lv_trigo_sin(d),co=lv_trigo_sin((d+90)%360);
            SEG(cx+co*(r-10)/32768,cy+si*(r-10)/32768,cx+co*r/32768,cy+si*r/32768,4,
                value>0&&i*100<=value*40?(i<15?0x78E5FD:c):0x425982);
        }
    }else if(kind==QG_QUOTA_RING){
        lv_draw_arc_dsc_t ring;
        lv_draw_arc_dsc_init(&ring);
        ring.center=(lv_point_t){x+w/2,y+h/2};
        ring.radius=(w<h?w:h)/2-2;ring.width=w>=40?5:3;
        ring.start_angle=0;ring.end_angle=360;ring.color=col(0x435372);
        lv_draw_arc(layer,&ring);
        if(value>0){
            ring.rounded=1;ring.start_angle=270;ring.end_angle=(270+value*360/100)%360;
            if(value>=100){ring.start_angle=0;ring.end_angle=360;}
            ring.color=col(c);lv_draw_arc(layer,&ring);
        }
    }else if(kind==QG_TOKEN_ICON){
        for(int j=2;j>=0;j--){
            uint32_t ink=j==2?0x3D75C0:j?0x60A2F0:0xA1E2FF;
            int center=h*(4+2*j)/12;
            for(int i=-h/5;i<=h/5;i++){
                int d=w*2/5-abs(i)*w*2/h;
                SEG(w/2-d,center+i,w/2+d+1,center+i,1,ink);
            }
        }
    }else{
#define P(x1,y1,x2,y2) SEG((x1)*w/24,(y1)*h/24,(x2)*w/24,(y2)*h/24,2,c)
        if(kind==QG_CODEX_ICON){
            P(4,5,11,12);P(11,12,4,19);P(12,19,21,19);
        }else if(kind==QG_NET_ICON){
            P(7,4,7,20);P(3,16,7,20);P(7,20,11,16);P(17,4,17,20);P(13,8,17,4);P(17,4,21,8);
        }else if(kind==QG_DISK_ICON){
            P(5,4,19,4);P(5,4,2,16);P(19,4,22,16);P(2,15,22,15);
            P(2,15,2,20);P(22,15,22,20);P(2,20,22,20);P(6,17,7,17);
        }else{
            P(2,5,22,5);P(2,5,2,17);P(2,17,22,17);P(22,5,22,17);
            if(kind==QG_MAC_ICON){P(12,17,12,21);P(7,21,17,21);}
            else for(int i=6;i<=18;i+=4){P(i,9,i,13);P(i,17,i,19);}
        }
#undef P
    }
#undef SEG
}
static void pulse_chart(int x,int y,int w,int h,int kind,int value,uint32_t color)
{
    if(kind<QG_SPEED_CHART || kind>QG_DISK_ICON || h<12 || w<12){native_failed=true;return;}
    if(value<0||value>100)value=0;
    // Curves have no scalar value. Use the existing per-widget value field
    // for their revision so two charts of the same series both invalidate.
    if(kind==QG_SPEED_CHART||kind==QG_CPU_CHART)value=curve_revision(kind);
    int key=-10-kind;
    app_widget(x,y,w,h,0,key,0,color,0,0,NULL);
    if(native_failed)return;
    for(unsigned i=0;i<WIDGET_LIMIT;i++){
        native_widget_t *v=&widgets[i];
        if(!v->seen||v->key!=key||v->x!=x||v->y!=y)continue;
        if(!v->chart){
            lv_obj_set_style_bg_opa(v->obj,LV_OPA_TRANSP,0);
            lv_obj_add_event_cb(v->obj,pulse_paint,LV_EVENT_DRAW_MAIN,v);
            v->chart=true;
        }
        if(v->align!=value || v->fg!=color){
            v->align=value;v->fg=color;lv_obj_invalidate(v->obj);
        }
        break;
    }
}
