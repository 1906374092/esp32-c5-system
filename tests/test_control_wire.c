// cc -std=c11 -Wall -Wextra -Werror -Imain -Isdk tests/test_control_wire.c -o /tmp/test_control_wire
#include "qg_control_wire.h"
#include <assert.h>
#include <stdio.h>

#define SESSION "0123456789abcdef"
#define CHALLENGE "a123456789abcdef"
#define DECK "01030204050607080a0b0c0d051006081511121317140d08"
#define START "S " SESSION " 45612345678 " CHALLENGE " "
#define END " 0 91 0 210 " DECK " e9b1bc 4142 4f4b 414243 - -"

static qg_control_frame_t f;
static bool parse(const char *input)
{
    char wire[651];
    assert(strlen(input)<sizeof wire);
    strcpy(wire,input);
    return qg_parse_control(wire,SESSION,&f);
}

int main(void)
{
    assert(parse(START "30" END));
    const qg_link_state_t *s=&f.value;
    assert(!f.reply && f.seq==UINT64_C(45612345678) && !strcmp(f.challenge,CHALLENGE));
    assert(s->flags==(QG_CONTROL|QG_CLIPS|QG_NOTIFY|QG_PLAYING));
    assert(s->volume==91 && !strcmp(s->title,"鱼") && !strcmp(s->artist,"AB"));
    assert(!strcmp(s->notice,"OK") && !strcmp(s->clip[0],"ABC") && !*s->clip[1]);
    assert(s->deck[2][0]==QG_CMD_JOIN && s->deck[0][7]==QG_CMD_LOCK);
    uint32_t n=0;
    assert(qg_control_arg(s,QG_CMD_CLIP,&n,f.seq) && n==23456780);
    n=1;
    assert(!qg_control_arg(s,QG_CMD_CLIP,&n,f.seq));
    n=101;
    assert(!qg_control_arg(s,QG_CMD_VOLUME,&n,f.seq));
    n=210;
    assert(qg_control_arg(s,QG_CMD_SEEK,&n,f.seq));
    n=211;
    assert(!qg_control_arg(s,QG_CMD_SEEK,&n,f.seq));
    n=0;
    assert(!qg_control_arg(s,QG_CMD_PROBE,&n,f.seq));
    assert(!qg_control_arg(s,0,&n,f.seq));
    assert(parse(START "31" END));
    assert(s->flags==QG_LOCKED && s->volume==255 && !*s->clip[0] && !*s->title && !*s->notice);
    assert(!qg_control_arg(s,QG_CMD_LOCK,&n,f.seq));
    assert(parse(START "2" END));
    assert(!*s->clip[0] && !*s->notice && !qg_control_arg(s,QG_CMD_CLEAR,&n,f.seq));
    assert(qg_control_arg(s,QG_CMD_LOCK,&n,f.seq));
    assert(!parse(START "2" END " extra"));
    assert(!parse(START "2 3 10 0 0 " DECK " - - - - - -"));
    assert(!parse(START "2 0 101 0 0 " DECK " - - - - - -"));
    assert(!parse(START "2 0 0 0 0 " DECK " e9b1 - - - - -"));
    assert(!parse(START "2 0 0 0 0 " DECK " 0041 - - - - -"));
    assert(!parse(START "2 0 0 0 0 " DECK " eda080 - - - - -"));
    assert(!parse(START "2 0 0 0 0 " DECK " 7f - - - - -"));
    assert(!parse(START "2 0 0 0 0 " DECK " - - - - -"));
    assert(!parse(START "2 0 0 0 0 0000 - - - - - -"));
    assert(!parse(START "2 0 0 0 0 01010204050607080a0b0c0d051006081511121317140d08 - - - - - -"));
    assert(!parse(START "2 0 0 0 0 1e030204050607080a0b0c0d051006081511121317140d08 - - - - - -"));
    assert(parse("R " SESSION " 120 " CHALLENGE " 4"));
    assert(f.reply && f.seq==120 && s->ack_status==QG_ACK_FAILED);
    assert(!parse("R " SESSION " 120 " CHALLENGE " 5"));
    assert(!parse("R " SESSION " 4294967296 " CHALLENGE " 1"));
    assert(!parse("R " SESSION " 0 " CHALLENGE " 1"));
    assert(!parse("R " SESSION " 1 x 0"));
    assert(!parse("R " CHALLENGE " 1 " CHALLENGE " 0"));
    assert(!parse("C " SESSION " 1 " CHALLENGE " 1 0"));
#ifdef QG_PULSE_TEST
    assert(parse(START "2048" END));
    assert(qg_control_arg(s,QG_CMD_PROBE,&n,f.seq));
    assert(!qg_control_arg(s,QG_CMD_PING,&n,f.seq));
    assert(!qg_control_arg(s,QG_CMD_LOCK,&n,f.seq));
    assert(parse(START "18432" END));
    assert(qg_control_arg(s,QG_CMD_PING,&n,f.seq));
#endif
    puts("QGX1 wire and permission checks passed");
}
