#pragma once
#include "shell_model.h"

// Commands never overlap the persistent application IDs, including unloaded apps.
enum {
    BTN_OFF=0, BTN_SCREEN=32, BTN_STANDBY, BTN_HOME, BTN_RECENTS, BTN_VOICE,
    BTN_COUNT=5, BTN_VERSION=1
};
_Static_assert((int)SHELL_MAX_APPS<BTN_SCREEN, "Reserve a new namespace before adding more app IDs");
typedef struct {
    uint8_t version,context,hold_index,bindings[BTN_COUNT];
} button_prefs_t;
_Static_assert(sizeof(button_prefs_t)==8,"Button preferences must remain byte-compatible");
static const button_prefs_t button_defaults={
    BTN_VERSION,1,1,{BTN_SCREEN,BTN_STANDBY,BTN_HOME,BTN_RECENTS,BTN_VOICE}
};
static const unsigned button_durations[]={400,600,800,1000};
static inline bool button_prefs_valid(const button_prefs_t *p)
{
    if(!p || p->version!=BTN_VERSION || p->context>1 ||
       p->hold_index>=sizeof(button_durations)/sizeof(button_durations[0]))return false;
    for(int i=0;i<BTN_COUNT;i++){
        int b=p->bindings[i];
        if(b>SHELL_MAX_APPS && (b<BTN_SCREEN || b>BTN_VOICE))return false;
    }
    return true;
}
static inline bool button_is_app(int binding)
{
    return binding>0 && binding<=SHELL_MAX_APPS;
}
static inline int button_bound_action(const button_prefs_t *p,int index)
{
    return index>=0 && index<BTN_COUNT?p->bindings[index]:BTN_OFF;
}
