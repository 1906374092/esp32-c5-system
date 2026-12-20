// cc -std=c11 -Wall -Wextra -Werror -Imain tests/test_buttons.c -o /tmp/test_buttons
#include "qg_buttons.h"
#include <assert.h>
#include <stdio.h>

static qg_button_state_t key;
static bool boot;
static unsigned hold;
static uint32_t base;

static void sample(unsigned at,bool pressed,qg_button_event_t expected)
{
    qg_button_event_t actual=qg_button_sample(&key,boot,pressed,base+at,hold);
    if(actual!=expected)fprintf(stderr,"%s at %u: got %d, expected %d\n",
                               boot?"BOOT":"PWR",at,actual,expected);
    assert(actual==expected);
}

static void start(void)
{
    key=(qg_button_state_t){0};
    hold=600;
    sample(0,false,QG_BTN_NONE);
    sample(20,false,QG_BTN_NONE);
}

static void tap(unsigned t)
{
    sample(t,true,QG_BTN_NONE);
    sample(t+20,true,QG_BTN_NONE);
    sample(t+60,false,QG_BTN_NONE);
    sample(t+80,false,QG_BTN_NONE);
}

static void clicks(void)
{
    const qg_button_event_t single=boot?QG_BTN_BOOT_CLICK:QG_BTN_PWR_CLICK;
    const qg_button_event_t twice=boot?QG_BTN_BOOT_DOUBLE:QG_BTN_PWR_DOUBLE;

    // Never issue an action for a key held through startup.
    key=(qg_button_state_t){0};
    sample(0,true,QG_BTN_NONE);
    sample(80,true,QG_BTN_NONE);
    sample(2000,true,QG_BTN_NONE);
    sample(2100,false,QG_BTN_NONE);
    sample(2120,false,QG_BTN_NONE);
    sample(2700,false,QG_BTN_NONE);
    tap(2800);
    sample(3130,false,single);

    // Contact bounce, including a glitch just before the single-click deadline.
    start();
    sample(60,true,QG_BTN_NONE);
    sample(72,false,QG_BTN_NONE);
    sample(80,true,QG_BTN_NONE);
    sample(100,true,QG_BTN_NONE);
    sample(161,false,QG_BTN_NONE);
    sample(164,true,QG_BTN_NONE);
    sample(170,false,QG_BTN_NONE);
    sample(190,false,QG_BTN_NONE);
    sample(429,true,QG_BTN_NONE);
    sample(435,false,single);
    sample(800,false,QG_BTN_NONE);

    // Second down starts inside the window and completes debounce outside it.
    start();
    tap(40);
    sample(360,true,QG_BTN_NONE);
    sample(380,true,QG_BTN_NONE);
    sample(410,false,QG_BTN_NONE);
    sample(430,false,twice);
    sample(900,false,QG_BTN_NONE);

    start();
    tap(40);
    sample(361,true,single);
    sample(381,true,QG_BTN_NONE);
    sample(421,false,QG_BTN_NONE);
    sample(441,false,QG_BTN_NONE);
    sample(701,false,single);
}

static void holds(void)
{
    for(unsigned ms=400;ms<=1000;ms+=200){
        start();
        hold=ms;
        sample(40,true,QG_BTN_NONE);
        sample(60,true,QG_BTN_NONE);
        hold=400; // Changes take effect on the next press.
        sample(39+ms,true,QG_BTN_NONE);
        sample(40+ms,true,QG_BTN_BOOT_LONG);
        sample(80+ms,true,QG_BTN_NONE);
        sample(100+ms,false,QG_BTN_NONE);
        sample(120+ms,false,QG_BTN_NONE);
        sample(600+ms,false,QG_BTN_NONE);
    }
    start();
    sample(40,true,QG_BTN_NONE);
    sample(60,true,QG_BTN_NONE);
    sample(639,false,QG_BTN_NONE);
    sample(659,false,QG_BTN_NONE);
    sample(919,false,QG_BTN_BOOT_CLICK);

    // Holding the second press supersedes the pending single click.
    start();
    tap(40);
    sample(180,true,QG_BTN_NONE);
    sample(200,true,QG_BTN_NONE);
    sample(800,true,QG_BTN_BOOT_LONG);
    sample(820,false,QG_BTN_NONE);
    sample(840,false,QG_BTN_NONE);
    sample(1400,false,QG_BTN_NONE);
}

int main(void)
{
    assert(qg_button_hold(0)==600 && qg_button_hold(500)==600 && qg_button_hold(5000)==600);
    for(int wrap=0;wrap<2;wrap++){
        base=wrap?UINT32_MAX-230:0;
        boot=true;
        clicks();
        holds();
        boot=false;
        clicks();
        start();
        sample(40,true,QG_BTN_NONE);
        sample(60,true,QG_BTN_NONE);
        sample(840,true,QG_BTN_NONE);
        sample(4400,true,QG_BTN_NONE);
        sample(4500,false,QG_BTN_NONE);
        sample(4520,false,QG_BTN_NONE);
        sample(5200,false,QG_BTN_NONE);
        tap(5300);
        sample(5700,false,QG_BTN_PWR_CLICK);
    }
    puts("PASS: BOOT/PWR startup, bounce, single/double, holds, PMIC ownership and timer wrap");
}
