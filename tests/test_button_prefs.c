// cc -std=c11 -Wall -Wextra -Werror tests/test_button_prefs.c -o /tmp/button-prefs
#include "../main/button_prefs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    const int actions[]={BTN_SCREEN,BTN_STANDBY,BTN_HOME,BTN_RECENTS,BTN_VOICE};
    button_prefs_t p=button_defaults;
    assert(button_prefs_valid(&p) && !button_prefs_valid(NULL));
    assert(p.context && button_durations[p.hold_index]==600);
    assert(button_bound_action(&p,-1)==BTN_OFF && button_bound_action(&p,BTN_COUNT)==BTN_OFF);
    for(int i=0;i<BTN_COUNT;i++){
        assert(button_bound_action(&p,i)==actions[i]);
        for(int b=0;b<=UINT8_MAX;b++){
            p.bindings[i]=(uint8_t)b;
            assert(button_is_app(b)==(b>=1 && b<=SHELL_MAX_APPS));
            bool ok=b==BTN_OFF || button_is_app(b) || (b>=BTN_SCREEN && b<=BTN_VOICE);
            assert(button_prefs_valid(&p)==ok);
            if(ok)assert(button_bound_action(&p,i)==b);
        }
        p=button_defaults;
    }
    for(int i=0;i<4;i++){
        p.hold_index=(uint8_t)i;
        assert(button_prefs_valid(&p) && button_durations[i]==400u+200u*i);
    }
    p.hold_index=4;assert(!button_prefs_valid(&p));
    p=button_defaults;p.version=0;assert(!button_prefs_valid(&p));
    p=button_defaults;p.context=2;assert(!button_prefs_valid(&p));
    p=button_defaults;p.context=0;p.bindings[2]=15;p.bindings[3]=BTN_OFF;
    uint8_t bytes[8];memcpy(bytes,&p,sizeof p);
    button_prefs_t loaded;memcpy(&loaded,bytes,sizeof loaded);
    assert(button_prefs_valid(&loaded) && !loaded.context);
    assert(button_bound_action(&loaded,2)==15 && button_bound_action(&loaded,3)==BTN_OFF);
    puts("PASS M20 button preferences: default gestures, hold time, app IDs, invalid data and blob round-trip");
}
