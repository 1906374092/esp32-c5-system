// Standalone decimal calculator. No floating-point helpers or library imports.
#include "qg_sdk.h"

enum { DIGITS=10, F=14, N=F+DIGITS, ENTRY=0, WAIT, VALUE, DIV_ZERO, RANGE };
typedef struct { uint8_t d[N], neg; } number_t;  // little-endian digits with F fractional places
typedef struct {
    number_t input, left, repeat;
    char entry[DIGITS+4];
    int len, phase, op, last;
} calc_t;
_Static_assert(sizeof(calc_t) <= QG_STATE_BYTES, "calculator state too large");

static void zero(number_t *v)
{
    for(int i=0;i<N;i++) v->d[i]=0;
    v->neg=0;
}
static void copy(number_t *dst,const number_t *src)
{
    for(int i=0;i<N;i++) dst->d[i]=src->d[i];
    dst->neg=src->neg;
}
static int top(const uint8_t *d)
{
    for(int i=N-1;i>=0;i--) if(d[i])return i;
    return -1;
}
static int compare(const uint8_t *a,const uint8_t *b)
{
    for(int i=N-1;i>=0;i--) if(a[i]!=b[i])return a[i]-b[i];
    return 0;
}
// Return borrow. The caller may subtract in place.
static int subtract(uint8_t *out,const uint8_t *a,const uint8_t *b)
{
    int borrow=0;
    for(int i=0;i<N;i++){
        int v=a[i]-b[i]-borrow;
        borrow=v<0;
        out[i]=(uint8_t)(v+10*borrow);
    }
    return borrow;
}
static int evaluate(const number_t *a,int op,const number_t *b,number_t *out)
{
    zero(out);
    if(op=='+' || op=='-'){
        int neg=b->neg^(op=='-');
        out->neg=a->neg;
        if(neg!=a->neg){
            if(compare(a->d,b->d)<0){
                subtract(out->d,b->d,a->d);
                out->neg=neg;
            }else subtract(out->d,a->d,b->d);
        }else{
            int carry=0;
            for(int i=0;i<N;i++){
                int v=a->d[i]+b->d[i]+carry;
                out->d[i]=(uint8_t)(v%10);
                carry=v/10;
            }
            if(carry)return RANGE;
        }
    }else if(op=='*'){
        // Accumulate each diagonal, keeping all guard digits before truncation.
        int carry=0;
        for(int k=0;k<2*N;k++){
            int v=carry;
            for(int i=k<N?0:k-N+1;i<N&&i<=k;i++)v+=a->d[i]*b->d[k-i];
            carry=v/10;
            if(k>=F+N && v)return RANGE;
            if(k>=F && k<F+N)out->d[k-F]=(uint8_t)(v%10);
        }
        out->neg=a->neg^b->neg;
        if(top(out->d)<0 && top(a->d)>=0 && top(b->d)>=0)return RANGE;
    }else{
        if(top(b->d)<0)return DIV_ZERO;
        number_t rem;
        zero(&rem);
        for(int k=N+F-1;k>=0;k--){
            int high=rem.d[N-1],q=0;
            for(int i=N-1;i>0;i--)rem.d[i]=rem.d[i-1];
            rem.d[0]=k>=F?a->d[k-F]:0;
            while(high || compare(rem.d,b->d)>=0){
                high-=subtract(rem.d,rem.d,b->d);
                q++;
            }
            if(k>=N && q)return RANGE;
            if(k<N)out->d[k]=(uint8_t)q;
        }
        out->neg=a->neg^b->neg;
        if(top(out->d)<0 && top(a->d)>=0)return RANGE;
    }
    if(top(out->d)<0)out->neg=0;
    return VALUE;
}

// Round only for presentation. Subsequent operations keep four or more guard digits.
static int render_number(const number_t *v,char *buf)
{
    number_t n;
    copy(&n,v);
    int hi=top(n.d),start=hi-DIGITS+1;
    if(start>0 && n.d[start-1]>=5){
        int i=start;
        while(i<N && n.d[i]==9)n.d[i++]=0;
        if(i==N){buf[0]=0;return 0;}
        n.d[i]++;
        if(i>hi)hi=i;
    }
    int j=0;
    if(hi>=0 && n.neg)buf[j++]='-';
    int low=start>0?start:0;
    while(low<hi&&!n.d[low])low++;
    int scientific=hi>=0 && hi<F-4;
    int units=scientific?hi:F;
    for(int i=hi>units?hi:units;i>=units;i--)buf[j++]='0'+(i>=start?n.d[i]:0);
    if(low<units && hi>=0){
        buf[j++]='.';
        for(int i=units-1;i>=low;i--)buf[j++]='0'+n.d[i];
    }
    if(scientific){
        int e=F-hi;
        buf[j++]='e';buf[j++]='-';
        if(e>=10)buf[j++]='1';
        buf[j++]='0'+e%10;
    }
    buf[j]=0;
    return j;
}
static void begin(calc_t *s)
{
    s->entry[0]='0';s->entry[1]=0;s->len=1;
    s->phase=ENTRY;s->last=0;
    zero(&s->input);
}
static void parse(calc_t *s)
{
    number_t *v=&s->input;
    zero(v);
    v->neg=s->entry[0]=='-';
    int dot=s->len;
    for(int i=v->neg;i<s->len;i++)if(s->entry[i]=='.')dot=i;
    for(int i=v->neg;i<s->len;i++)
        if(i!=dot)v->d[F+dot-i-(i<dot)]=(uint8_t)(s->entry[i]-'0');
}
static void press(calc_t *s,int key)
{
    int digit=key>='0'&&key<='9';
    if(!s->len||key=='C'||(s->phase>=DIV_ZERO && (digit||key=='.'))){
        s->op=0;begin(s);
    }
    if(key<=0||key=='C'||s->phase>=DIV_ZERO)return;
    if(digit||key=='.'){
        if(s->phase!=ENTRY)begin(s);
        int count=0,dot=0;
        for(int i=0;i<s->len;i++){
            if(s->entry[i]=='.')dot=1;
            else if(s->entry[i]!='-')count++;
        }
        if(key=='.'&&dot)return;
        if(digit&&count>=DIGITS)return;
        if(digit&&!dot&&count==1&&s->entry[s->len-1]=='0')s->len--;
        s->entry[s->len++]=(char)key;s->entry[s->len]=0;
        parse(s);return;
    }
    if(key==8){
        if(s->phase!=ENTRY)return;
        if(s->len<=1+s->input.neg)begin(s);
        else {s->entry[--s->len]=0;parse(s);}
        return;
    }
    if(key=='S'){
        if(s->phase==WAIT)begin(s);
        if(s->phase==ENTRY){
            if(s->input.neg){
                for(int i=0;i<s->len;i++)s->entry[i]=s->entry[i+1];
                s->len--;
            }else{
                for(int i=s->len;i>=0;i--)s->entry[i+1]=s->entry[i];
                s->entry[0]='-';s->len++;
            }
        }
        s->input.neg^=1;s->last=0;return;
    }
    number_t out;
    if(key=='%'){
        if(s->phase==WAIT)return;
        number_t percent;
        zero(&percent);percent.d[F-2]=1;
        s->phase=evaluate(&s->input,'*',&percent,&out);
        if(s->phase!=VALUE)return;
        if(s->op=='+'||s->op=='-')s->phase=evaluate(&s->left,'*',&out,&s->input);
        else copy(&s->input,&out);
        s->last=0;return;
    }
    if(key!='='&&key!='+'&&key!='-'&&key!='*'&&key!='/')return;
    if(s->op && s->phase==WAIT && key!='='){s->op=key;return;}
    if(key=='=' && !s->op && s->last){
        copy(&s->left,&s->input);copy(&s->input,&s->repeat);
        s->op=s->last;
    }
    if(s->op){
        copy(&s->repeat,&s->input);
        s->phase=evaluate(&s->left,s->op,&s->repeat,&out);
        if(s->phase!=VALUE)return;
        copy(&s->input,&out);
    }
    if(key=='='){
        s->last=s->op;s->op=0;s->phase=VALUE;
    }else{
        s->last=0;s->op=key;s->phase=WAIT;copy(&s->left,&s->input);
    }
}

static const char *symbol(int key)
{
    switch(key){
        case '/':return "÷";
        case '*':return "×";
        case '-':return "-";
        case '+':return "+";
        case 'S':return "±";
        case 'C':return "AC";
        case '=':return "=";
        case '%':return "%";
        case '.':return ".";
        default:return "";
    }
}

void qg_app(const qg_sdk_t *api)
{
    if(!api || api->abi!=QG_ABI || !api->state)return;
    calc_t *s=(calc_t *)api->state;
    press(s,api->action);
    char result[24],lhs[24],rhs[24],expression[60];
    int len=s->phase==ENTRY?s->len:render_number(&s->input,result);
    if(!len)s->phase=RANGE;
    int error=s->phase>=DIV_ZERO,land=api->width>api->height;
    const char *display=error?(s->phase==DIV_ZERO?"不能除以零":"超出范围"):
                        s->phase==ENTRY?s->entry:result;
    api->result(display);
#ifdef QG_DAYBREAK
    enum { FG=0xF2F6FF, DIGIT=0x1C2940, SOFT=0x263754, ACCENT=0x2D64EC,
           OP_BG=0x263754, OP_FG=0x94BAFF, ACCENT_FG=0xFFFFFF, MUTED=0xA9B9D5,
           CLEAR=0x452C3C, CORAL=0xFF9F85, RADIUS=14 };
#else
    enum { FG=0xF2F7FF, DIGIT=0x192C43, SOFT=0x27435D, ACCENT=0x7CE3D3,
           OP_BG=0x123D42, OP_FG=ACCENT, ACCENT_FG=0x082C30, MUTED=0xABBDD1,
           CLEAR=0x492C35, CORAL=0xFFAB97, RADIUS=18 };
#endif
    int right=land?173:304,op=s->op?s->op:s->last;
    api->button(12,8,44,44,RADIUS,-1,DIGIT,FG,24,"‹");
    api->text(66,18,100,18,0,FG,"计算器");
    api->button(land?91:232,land?220:8,land?82:74,44,19,8,SOFT,FG,18,"退格");
    if(op){
        render_number(&s->left,lhs);
        if(s->last){
            render_number(&s->repeat,rhs);
            api->format(expression,sizeof expression,"%s %s %s =",lhs,symbol(op),rhs);
        }else api->format(expression,sizeof expression,"%s %s",lhs,symbol(op));
        int length=0;
        while(expression[length])length++;
        int two_lines=s->last && length>(land?17:31);
        if(two_lines){
            api->format(expression,sizeof expression,"%s %s",lhs,symbol(op));
            api->text(10,land?64:52,right-10,14,2,MUTED,expression);
            api->format(expression,sizeof expression,"%s =",rhs);
        }
        api->text(10,land?87:two_lines?69:55,right-10,14,2,MUTED,expression);
    }
    int px=error?24:len<=(land?4:9)?48:len<=(land?7:13)?32:
           len<=(land?11:18)?24:len<=15?18:14;
    api->text(10,(land?145:op&&s->last?114:106)-px*3/5,right-10,px,2,error?CORAL:FG,display);
    static const char keys[]="CS%/789*456-123+0 .=";
    int x0=land?188:12,y0=land?8:146,w=land?66:68,h=land?47:52;
    for(int i=0;i<20;i++){
        int key=keys[i];
        if(key==' ')continue;
        int active=key==s->op && s->phase==WAIT;
        int primary=key=='=' || active;
        int op_key=i%4==3;
        int bg=primary?ACCENT:op_key?OP_BG:key=='C'?CLEAR:i<3?SOFT:DIGIT;
        int fg=primary?ACCENT_FG:op_key?OP_FG:key=='C'?CORAL:FG;
        char number[2]={(char)key,0};
        const char *name=key>='0'&&key<='9'?number:symbol(key);
        api->button(x0+i%4*(w+6),y0+i/4*(h+6),key=='0'?2*w+6:w,h,
                    RADIUS,key,bg,fg,key=='C'?18:24,name);
    }
}
