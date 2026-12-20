/* From the project root:
   cc -std=c11 -I sdk -Wall -Wextra -Werror -fsanitize=address,undefined \
      apps/calculator/{calculator,test_calculator}.c -o /tmp/qg-calculator && /tmp/qg-calculator
*/
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "qg_sdk.h"

static _Alignas(8) uint8_t state[QG_STATE_BYTES];
static char value[48], history[64];
static int keys[128], nkey, text_count;
static qg_sdk_t api;

static void save(const char *s)
{
    assert(strlen(s)<sizeof value);
    strcpy(value,s);
}
static void text(int x,int y,int w,int px,int align,uint32_t color,const char *s)
{
    (void)color;
    assert(x>=0 && y>=0 && w>0 && x+w<=api.width && y+px<=api.height);
    assert(s && *s && strlen(s)<60 && align>=0 && align<=2);
    if(px==14 && y<100)strcpy(history,s);
    text_count++;
}
static void button(int x,int y,int w,int h,int r,int action,uint32_t bg,
                   uint32_t fg,int px,const char *s)
{
    assert(x>=0 && y>=0 && w>=44 && h>=44 && x+w<=api.width && y+h<=api.height);
    assert(r>=0 && r<=h/2 && bg!=fg && s && *s && px>=14);
    assert(action>=-1 && action<127 && !keys[action+1]);
    keys[action+1]=1;
    nkey++;
}
static void send(int action)
{
    memset(keys,0,sizeof keys);
    nkey=text_count=0;
    history[0]=value[0]=0;
    api.action=action;
    qg_app(&api);
    assert(value[0] && nkey==21 && text_count>=2);
    assert(keys[0] && keys[8+1]);
    for(const char *p="CS%/789*456-123+0.=";*p;p++)assert(keys[(int)*p+1]);
}
static void check(const char *actions,const char *expected)
{
    send('C');
    for(const char *p=actions;*p;p++)send(*p);
    send(0);
    if(strcmp(value,expected)){
        fprintf(stderr,"FAIL %s -> %s, wanted %s\n",actions,value,expected);
        assert(0);
    }
}
int main(void)
{
    api=(qg_sdk_t){.abi=QG_ABI,.state=state,.format=snprintf,.result=save,.text=text,.button=button};
    for(int land=0;land<2;land++){
        api.width=land?480:320;
        api.height=land?276:436;
        send(0);
        check("","0");check("C12+34=","46");check("7*8=","56");
        check("2+3*4=","20");check("2+3===","11");check("7/+*3=","21");
        check("S0.5*6=","-3");check("1-4=","-3");check("9+S4=","5");
        check("S3*S3=","9");check("9SS=","9");check("50S%","-0.5");
        check("00000123\b","12");check("5.70\b","5.7");check("S1\b","0");
        check("001.2.3","1.23");check("0.1+0.2=","0.3");check("1/3*3=","1");
        check("200+10%=","220");check("200-10%=","180");check("200*10%=","20");
        check("200/10%=","2000");check("0.25/0.5=","0.5");check("7/0=","不能除以零");
        check("7/0=12","12");check("7/0=C","0");check("3/0=*","不能除以零");
        check("12345678901","1234567890");check("9999999999+1=","超出范围");
        check("9999999999*9999999999=","超出范围");
        check("9999999999/9999999999=","1");
        check("1111111111/9=","123456790.1");
        assert(!strcmp(history,"1111111111 ÷ 9 ="));
        check("9999999999/3=","3333333333");check("1/9999999999=","1e-10");
        check("0.000000001%","1e-11");check("0.000000001*0.000000001=","超出范围");
        check("S0=","0");check("S9+9=","0");check("2+=44","44");
        check("9*9=+1=","82");check("5+4=55","55");check("0.1+0.2-0.3=","0");
        check("9999999999+0=","9999999999");
        char sequence[40],expected[40];
        for(int a=-27;a<=27;a++)for(int b=0;b<=43;b++)for(int k=0;k<3;k++){
            snprintf(sequence,sizeof sequence,"%s%d%c%d=",a<0?"S":"",a<0?-a:a,"+-*"[k],b);
            snprintf(expected,sizeof expected,"%d",k==0?a+b:k==1?a-b:a*b);
            check(sequence,expected);
        }
    }
    puts("PASS: native calculator, both layouts, 14520 integer cases, decimals and boundaries");
}
