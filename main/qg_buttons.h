#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    QG_BTN_NONE, QG_BTN_PWR_CLICK, QG_BTN_PWR_DOUBLE,
    QG_BTN_BOOT_CLICK, QG_BTN_BOOT_DOUBLE, QG_BTN_BOOT_LONG
} qg_button_event_t;

enum { QG_BTN_DEBOUNCE_MS=18, QG_BTN_DOUBLE_MS=260, QG_BTN_PWR_LIMIT_MS=800 };

typedef struct {
    uint32_t changed, pressed, released;
    uint16_t hold;
    bool raw, down, armed, pending, second, consumed;
} qg_button_state_t;

static inline unsigned qg_button_hold(unsigned ms)
{
    return ms==400 || ms==600 || ms==800 || ms==1000 ? ms : 600;
}

// One zero-initialized state per key. Durations use unsigned deltas so a tick
// wrap cannot complete a press. An initially held strap must be released first.
static inline qg_button_event_t qg_button_sample(qg_button_state_t *s,bool boot,
                                                bool pressed,uint32_t now,unsigned hold)
{
    if(pressed!=s->raw){s->raw=pressed;s->changed=now;}
    bool stable=now-s->changed>=QG_BTN_DEBOUNCE_MS;
    if(!s->armed){
        if(stable && !pressed)s->armed=true;
        return QG_BTN_NONE;
    }

    // A second press that started inside the window can finish debouncing
    // after its deadline. A noise spike alone never cancels the first click.
    qg_button_event_t event=QG_BTN_NONE;
    if(s->pending && (pressed?s->changed:now)-s->released>QG_BTN_DOUBLE_MS){
        s->pending=false;
        event=boot?QG_BTN_BOOT_CLICK:QG_BTN_PWR_CLICK;
    }
    if(stable && pressed && !s->down){
        s->down=true;
        s->pressed=s->changed;
        s->hold=boot?qg_button_hold(hold):(unsigned)QG_BTN_PWR_LIMIT_MS;
        s->second=s->pending;
        s->pending=s->consumed=false;
    }
    if(!s->down || (!pressed && !stable))return event;

    // Measure to the first release edge, not to its debounce confirmation.
    // The PMIC owns a held PWR. No board shutdown or delayed click is sent.
    if(!s->consumed && (pressed?now:s->changed)-s->pressed>=s->hold){
        s->consumed=true;
        if(boot)event=QG_BTN_BOOT_LONG;
    }
    if(!pressed){
        s->down=false;
        if(!s->consumed){
            if(s->second)event=boot?QG_BTN_BOOT_DOUBLE:QG_BTN_PWR_DOUBLE;
            else {s->pending=true;s->released=s->changed;}
        }
    }
    return event;
}
