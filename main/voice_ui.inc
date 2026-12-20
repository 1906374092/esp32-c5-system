// Included by apps_ui.inc. Only the LVGL task owns these widgets and the
// in-memory transcript. No microphone sample, activation code or chat hits TF.
EMBED(voice_orb);
enum { VX_PAUSE=166, VX_HISTORY, VX_OLDER, VX_NEWER, VX_DONE };
enum { VO_BACK,VO_CHAT,VO_MIC,VO_PAUSE,VO_PLAY,VO_END,VO_WIFI };
enum { VO_LISTEN,VO_QUIET,VO_THINK,VO_SPEAK, VO_TURNS=8, VO_BG=0x171E3C, VO_HINT=0xC7D4FF };
#define VO_IMAGE(wid,ht,fmt,depth,off) { \
    .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=fmt,.w=wid,.h=ht,.stride=(wid)*(depth)}, \
    .data_size=(wid)*(ht)*(depth),.data=voice_orb_start+(off) }
#define VO_FACE(n) VO_IMAGE(64,56,LV_COLOR_FORMAT_RGB565,2,192*192*2+(n)*64*56*2)
#define VO_GLYPH(n) VO_IMAGE(20,20,LV_COLOR_FORMAT_ARGB8888,4,192*192*2+3*64*56*2+(n)*20*20*4)
static const lv_image_dsc_t voice_orb=VO_IMAGE(192,192,LV_COLOR_FORMAT_RGB565,2,0);
static const lv_image_dsc_t voice_faces[]={VO_FACE(0),VO_FACE(1),VO_FACE(2)};
static const lv_image_dsc_t voice_glyphs[]={
    VO_GLYPH(0),VO_GLYPH(1),VO_GLYPH(2),VO_GLYPH(3),VO_GLYPH(4),VO_GLYPH(5),VO_GLYPH(6)
};
#undef VO_GLYPH
#undef VO_FACE
#undef VO_IMAGE

typedef struct { unsigned turn; char question[320],reply[640]; } voice_entry_t;
static voice_entry_t *voice_log;
static int voice_count,voice_head,voice_index;
static bool voice_session,voice_review,voice_resume;
static int64_t voice_duration,voice_at;
static int voice_second;
static lv_obj_t *voice_clock;

static bool voice_live(void)
{
    return audio.voice>=QG_VOICE_CONNECTING && audio.voice<=QG_VOICE_SPEAKING;
}
static void voice_clear(void)
{
    if(voice_log){
        memset(voice_log,0,VO_TURNS*sizeof(*voice_log));
        free(voice_log);voice_log=NULL;
    }
    voice_head=voice_count=voice_index=0;
    voice_duration=0;
    voice_session=false;
}
static void voice_leave(bool close)
{
    qg_audio_command(QG_STOP,close);
    voice_at=0;
    voice_review=voice_resume=false;
    if(close) voice_clear();
}
static void voice_remember(void)
{
    if(!voice_session || !audio.turn || !audio.text[0] ||
       (audio.voice!=QG_VOICE_SPEAKING && audio.voice!=QG_VOICE_LISTENING &&
        audio.voice!=QG_VOICE_PAUSED)) return;
    // On this target malloc prefers external RAM. Only allocate on a real reply.
    if(!voice_log) voice_log=calloc(VO_TURNS,sizeof(*voice_log));
    if(!voice_log) return;
    if(!voice_count || voice_log[voice_head].turn!=audio.turn){
        if(voice_count)voice_head=(voice_head+1)%VO_TURNS;
        if(voice_count<VO_TURNS)voice_count++;
    }
    voice_entry_t *e=voice_log+voice_head;
    if(e->turn==audio.turn && !strcmp(e->reply,audio.text) && !strcmp(e->question,audio.question))return;
    e->turn=audio.turn;
    snprintf(e->question,sizeof e->question,"%s",audio.question);
    snprintf(e->reply,sizeof e->reply,"%s",audio.text);
    if(!voice_review && audio.voice==QG_VOICE_SPEAKING)subtitle_y=INT16_MAX;
}

static void voice_glyph(lv_obj_t *p,int x,int y,int id,int color)
{
    lv_obj_t *o=image(p,x,y,&voice_glyphs[id]);
    if(color!=WHITE){
        lv_obj_set_style_image_recolor(o,col(color),0);
        lv_obj_set_style_image_recolor_opa(o,255,0);
    }
}
static void voice_button(int x,int w,int y,int glyph,const char *title,int code,int bg,int fg)
{
    lv_obj_t *o=box(root,x,y,w,46,23,bg,255);
    int tx=(w-(int)strlen(title)/3*18-26)/2;
    voice_glyph(o,tx,13,glyph,fg);
    mid(o,26,(46-F18->line_height)/2,w-26,F18,fg,title);
    hit(x,y,w,46,EXTRA_ACT,code);
}
static int voice_mood(void)
{
    if(audio.voice==QG_VOICE_PAUSED || (audio.voice==QG_VOICE_IDLE && voice_session))return VO_QUIET;
    if(audio.voice==QG_VOICE_THINKING || audio.voice==QG_VOICE_CONNECTING)return VO_THINK;
    return audio.voice==QG_VOICE_SPEAKING?VO_SPEAK:VO_LISTEN;
}
static void voice_header(void)
{
    voice_glyph(root,16,16,VO_BACK,WHITE);
    hit(1,3,48,46,GO_BACK,0);
    left(root,53,16,48,F18,WHITE,"小智");
    if(voice_live()||audio.voice==QG_VOICE_PAUSED){
        if(audio.voice==QG_VOICE_LISTENING)box(root,100,23,7,7,4,TEAL,255);
        voice_clock=left(root,113,18,72,F14,VO_HINT,"");
    }
    if(net.connected)voice_glyph(root,W-68,16,VO_WIFI,WHITE);
    if(audio.voice!=QG_VOICE_ACTIVATION && audio.voice!=QG_VOICE_CONNECTING){
        voice_glyph(root,W-106,16,VO_CHAT,WHITE);
        hit(W-118,3,44,46,EXTRA_ACT,VX_HISTORY);
    }
    lv_obj_t *battery=box(root,W-39,20,23,13,4,DIM,255);
    box(battery,1,1,21,11,3,VO_BG,255);
    if(sys.battery>=0){
        int level=clamp((sys.battery*17+50)/100,1,17);
        box(battery,3,3,level,7,2,sys.charging?TEAL:sys.battery<=15?CORAL:WHITE,255);
    }else mid(battery,0,-2,23,F14,DIM,"-");
    box(root,W-15,24,2,5,1,DIM,255);
    navigation_bar();
}
static void voice_tick(void)
{
    if(audio.voice==QG_VOICE_ACTIVATION)voice_session=false;
    voice_remember();
    bool running=voice_live() && !voice_review;
    if(running && voice_at && now_ms>voice_at)voice_duration+=now_ms-voice_at;
    voice_at=now_ms;
    if(sleeping || voice_review || redraw)return;
    int sec=(int)(voice_duration/1000);
    if(voice_clock && sec!=voice_second){
        char buf[24];time_text(buf,sizeof buf,sec);
        lv_label_set_text(voice_clock,buf);voice_second=sec;
    }
}
static void voice_caption(int x,int y,int w,int h,const char *text,const lv_font_t *font,bool center)
{
    lv_obj_t *clip=box(root,x,y,w,h,0,VO_BG,0);
    int width=w-5;
    // Balance short replies instead of leaving punctuation on its own line.
    const char *last=strrchr(text,'\n');
    if(!last || voice_review){
        lv_point_t full;
        lv_text_get_size(&full,last?last+1:text,font,0,4,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
        if(full.x>width && full.x<2*width-26){
            int candidate=(full.x+1)/2+12;
            if(voice_review && candidate<3*width/4)candidate=3*width/4;
            lv_point_t size;
            lv_text_get_size(&size,text,font,0,4,candidate,LV_TEXT_FLAG_NONE);
            if(size.y<=(voice_review?h:2*font->line_height+4))width=candidate;
        }
    }
    subtitle_label=label(clip,center?(w-width)/2:0,0,width,font,WHITE,center?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,text);
    lv_obj_set_style_text_line_space(subtitle_label,4,0);
    lv_obj_update_layout(subtitle_label);
    subtitle_max=lv_obj_get_height(subtitle_label)-h;
    if(subtitle_max<0)subtitle_max=0;
    subtitle_y=clamp(subtitle_y,0,subtitle_max);
    lv_obj_set_y(subtitle_label,-subtitle_y);
    if(subtitle_max)box(clip,w-3,1,3,h-2,2,SOFT,255);
}
static void voice_history(void)
{
    int x=land()?43:14,w=W-2*x;
    box(root,x,land()?23:44,w,land()?274:386,22,0x222C51,255);
    int ty=land()?42:66;
    left(root,x+20,ty,w-120,F18,WHITE,"本次对话");
    if(voice_count){
        voice_index=clamp(voice_index,0,voice_count-1);
        int k=(voice_head+VO_TURNS-voice_index)%VO_TURNS;
        const voice_entry_t *e=voice_log+k;
        char page_no[24];snprintf(page_no,sizeof page_no,"%d / %d",voice_count-voice_index,voice_count);
        mid(root,x+w-100,ty,81,F14,TEAL,page_no);
        char content[1024];
        snprintf(content,sizeof content,"你  %s\n\n小智  %s",e->question[0]?e->question:"语音消息",e->reply);
        voice_caption(x+20,ty+36,w-40,land()?140:237,content,F18,false);
    }else{
        mid(root,x+18,ty+70,w-36,F18,DIM,"还没有对话记录");
    }
    int by=land()?234:363;
    if(voice_count){
        if(voice_index+1<voice_count)
            button(x+10,by,62,44,"上一轮",EXTRA_ACT,VX_OLDER,false);
        if(voice_index>0)
            button(x+w-72,by,62,44,"下一轮",EXTRA_ACT,VX_NEWER,false);
    }
    xbtn(x+81,by,w-162,44,voice_resume?"继续对话":"返回",VX_DONE,true);
}

static void voice_controls(bool speak,bool paused,bool connect)
{
    int y=land()?215:350;
    int center=land()?340:160;
    if(connect){
        voice_button(center-60,120,y,VO_END,"结束",XT_STOP,0xCF385E,WHITE);
        return;
    }
    int bw=speak?(land()?78:84):104,step=speak?(land()?83:92):59;
    voice_button(center-step-bw/2,bw,y,paused?VO_PLAY:VO_PAUSE,paused?"继续":"暂停",
                 paused?XT_TALK:VX_PAUSE,paused?0xEDEEFF:0x343E6A,paused?0x4137AC:WHITE);
    if(speak)voice_button(center-bw/2,bw,y,VO_MIC,"打断",XT_TALK,0xEDEEFF,0x4137AC);
    voice_button(center+step-bw/2,bw,y,VO_END,"结束",XT_STOP,0xCF385E,WHITE);
}
static void assistant_screen(void)
{
    voice_clock=NULL;
    voice_second=-1;
    box(root,0,0,W,H,0,VO_BG,255);
    if(voice_review){voice_history();return;}
    const bool portrait=!land(),speak=audio.voice==QG_VOICE_SPEAKING;
    const bool paused=audio.voice==QG_VOICE_PAUSED,think=audio.voice==QG_VOICE_THINKING;
    const bool connect=audio.voice==QG_VOICE_CONNECTING;
    const int ox=portrait?64:17,oy=portrait?45:61;
    const int x=portrait?14:215,w=portrait?292:250,center=x+w/2;
    const int y=portrait?245:91;
    image(root,ox,oy,&voice_orb);
    int mood=voice_mood();
    if(mood!=VO_LISTEN)image(root,ox+64,oy+68,&voice_faces[mood-1]);
    voice_header();
    if(!net.connected){
        line(x,y,w,F24,WHITE,"请先连接 Wi-Fi",true);
        line(x,y+45,w,F14,VO_HINT,"配网后即可使用小智",true);
        PAIR("网络设置","手机配网",WIFI,XT_PORTAL);
    }else if(audio.voice==QG_VOICE_ACTIVATION){
        // Keep activation data out of history. The service polls automatically.
        line(x,y-28,w,F14,VO_HINT,"首次激活",true);
        line(x,y,w,F24,WHITE,audio.status,true);
        voice_caption(x,y+44,w,77,audio.text,F14,true);
        xbtn(W/2-77,H-90,154,44,"稍后激活",XT_STOP,false);
    }else if(audio.voice==QG_VOICE_ERROR){
        line(x,y-20,w,F18,VO_HINT,"连接已停止",true);
        voice_caption(x,y+17,w,92,audio.status,F18,true);
        PAIR("网络设置","重试",WIFI,XT_TALK);
    }else if(audio.voice==QG_VOICE_IDLE){
        bool activated=!strcmp(audio.status,"已激活，开始对话");
        line(x,y,w,F24,WHITE,activated?audio.status:voice_session?"对话已结束":"你好，我是小智",true);
        line(x,y+42,w,F14,VO_HINT,voice_session?"麦克风已关闭":"开启后可以连续对话",true);
        voice_button(center-77,154,portrait?350:193,VO_MIC,voice_session?"再次对话":"开始对话",
                     XT_TALK,0xF1F1FF,0x4137AC);
    }else{
        if(speak||think){
            int top=portrait?230:59;
            const int bottom=portrait?340:205;
            const char *text=speak?audio.text:audio.question;
            if(!text[0])text=speak?"正在播放语音":"请稍候";
            const bool question=speak && audio.question[0];
            lv_point_t size;
            lv_text_get_size(&size,text,F18,0,4,w-5,LV_TEXT_FLAG_NONE);
            int room=bottom-top-32-(question?23:0);
            if(size.y<room)top+=clamp((room-size.y)/2,0,25);
            line(x,top,w,F18,VO_HINT,speak?"小智正在回答":"正在思考",true);
            top+=32;
            if(question){
                char question_text[336];snprintf(question_text,sizeof question_text,"你 · %s",audio.question);
                line(x,top,w,F14,VO_HINT,question_text,true);
                top+=23;
            }
            voice_caption(x,top,w,bottom-top,text,F18,true);
        }else{
            const char *head=paused?"麦克风已关闭":connect?"正在连接":audio.turn?"请继续说":"我在听";
            const char *desc=paused?(audio.status[0]?audio.status:"点按继续，即可接着聊"):
                connect?"正在连接小智服务":audio.turn?"你可以直接接着问":"说完后我会自动回答";
            line(x,y,w,F24,WHITE,head,true);
            line(x,y+45,w,F14,VO_HINT,desc,true);
        }
        voice_controls(speak,paused,connect);
    }
    voice_tick();
}
static bool voice_back(void)
{
    if(!voice_review)return false;
    voice_review=false;
    subtitle_y=0;
    // Closing review can race the service's pause acknowledgement. In either
    // case the explicit Continue tap requests listening again.
    if(voice_resume && net.connected && (audio.voice==QG_VOICE_PAUSED ||
       audio.voice==QG_VOICE_LISTENING || audio.voice==QG_VOICE_SPEAKING ||
       audio.voice==QG_VOICE_THINKING))
        qg_audio_command(QG_TALK,0);
    voice_resume=false;
    draw();
    return true;
}
static bool voice_action(int code)
{
    switch(code){
    case VX_HISTORY:
        voice_remember();
        voice_resume=voice_live() && audio.voice!=QG_VOICE_ACTIVATION;
        if(voice_resume && !qg_audio_command(QG_PAUSE,0)){message("音频忙，请重试");return true;}
        voice_review=true;voice_index=subtitle_y=0;draw();
        return true;
    case VX_DONE:return voice_back();
    case VX_OLDER:case VX_NEWER:
        voice_index+=code==VX_OLDER?1:-1;
        subtitle_y=0;draw();return true;
    case XT_TALK:
        if(!qg_audio_command(QG_TALK,0)){message("音频忙，请重试");return true;}
        if(audio.voice==QG_VOICE_IDLE||audio.voice==QG_VOICE_ERROR)voice_clear();
        voice_session=true;
        voice_at=now_ms;subtitle_y=0;
        return true;
    case XT_STOP:case VX_PAUSE:
        if(!qg_audio_command(code==VX_PAUSE?QG_PAUSE:QG_STOP,0))message("音频忙，请重试");
        return true;
    default:return false;
    }
}
