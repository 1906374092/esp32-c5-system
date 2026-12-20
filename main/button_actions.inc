// Dispatch on the display task only. A wake consumes the whole gesture.
static void wake_screen(void)
{
    sleeping=false;
    qg_link_state(&companion);
    if(!companion.link||sd_locked()||!(companion.flags&QG_NOTIFY))sd_privacy();
    if(page==SUN&&sd_view==SD_IDLE)go(HOME);
    else draw();
    lv_refr_now(NULL);
    platform.backlight(s->prefs.brightness);
}

static void manual_sleep(void)
{
    // Stop capture before blanking. The foreground page is redrawn on wake.
    if(page==EXTRA){
        if(view==ASSISTANT)voice_leave(false);
        if(view==CAMERA || view==PHOTO || view==GALLERY || view==CROP)
            qg_media_view(MEDIA_OFF,land(),0,0,0);
    }
    sd_photo_release();
    sleeping=true;
    platform.backlight(0);
}

static void button_voice(void)
{
    if(page==EXTRA && view==ASSISTANT){
        qg_audio_snapshot(&audio);
        if(voice_live() || audio.voice==QG_VOICE_PAUSED || voice_review){
            voice_leave(false);
            draw();
            return;
        }
    }else open_app(APP_AI);
    if(page!=EXTRA || view!=ASSISTANT)return;
    if(!net.connected){message("请先连接 Wi-Fi");return;}
    if(audio.voice!=QG_VOICE_ACTIVATION)voice_action(XT_TALK);
}

static bool button_in_app(void)
{
    if(page==FOCUS){dispatch(START_PAUSE,0);return true;}
    if(page==SUN && sd_view==SD_IDLE){sd_step(1);return true;}
    if(page!=EXTRA)return false;
    switch(view){
        case CAMERA:extra_action(XT_SHOT);return true;
        case PLAYER:extra_action(XT_PLAY);return true;
        case PHOTO:
        case GALLERY:
            if(choosing)return false;
            if(!media.count){message("相册为空");return true;}
            if(view==GALLERY)enter(PHOTO);
            else {photo_index=(photo_index+1)%media.count;draw();}
            return true;
        case ASSISTANT:
            if(voice_review)return voice_back();
            qg_audio_snapshot(&audio);
            if(audio.voice==QG_VOICE_SPEAKING || audio.voice==QG_VOICE_THINKING ||
               audio.voice==QG_VOICE_PAUSED){
                voice_action(XT_TALK);return true;
            }
            // Do not open the microphone on an idle page with a stray click.
            return voice_live();
        default:return false;
    }
}

void ui_button(qg_button_event_t event,int64_t now)
{
    if(event<=QG_BTN_NONE || event>QG_BTN_BOOT_LONG || pressed)return;
    now_ms=last_input=now;
    if(sleeping){wake_screen();return;}
    if(buttons_test_event(event) || pending_native || market_busy || applying)return;
    int binding=buttons_binding(event);
    if(binding==BTN_OFF)return;
    if(event==QG_BTN_BOOT_CLICK && buttons_context_enabled() && button_in_app())return;
    if(button_is_app(binding)){
        if(!shell_installed(s,binding)){message("应用已卸载，请重新绑定");return;}
        open_app(binding);return;
    }
    switch(binding){
        case BTN_SCREEN:manual_sleep();break;
        case BTN_STANDBY:
            if(page==SUN && sd_view==SD_IDLE)go(HOME);
            else widget_route(WG_IDLE);
            break;
        case BTN_HOME:go(HOME);break;
        case BTN_RECENTS:dispatch(page==RECENTS?GO_HOME:TASKS,0);break;
        case BTN_VOICE:button_voice();break;
    }
}
