// Included by qg_link.c. The UI only exchanges bounded snapshots with the
// transport task. No network, crypto, allocation or blocking wait on touch.
typedef struct {
    uint32_t seq,arg;
    uint8_t id,attempts;
    int64_t start;
} control_request_t;
static portMUX_TYPE control_lock=portMUX_INITIALIZER_UNLOCKED;
static qg_link_state_t shared;
static control_request_t pending;
static uint32_t next_control,revision,notice_number;
static uint64_t last_state;
static int64_t state_at;
static char challenge[17];
static struct sockaddr_in control_peer;

static bool fast_link(void)
{
    unsigned page=front;
    if(page==13 || page==14 || page==17)return true;
#ifdef QG_PULSE_TEST
    if(shared.flags&QG_BENCH)return true;
#endif
    return false;
}

// Called only by the transport task. last_state is retained until the boot
// session changes so expiring a peer does not make previous frames valid.
static void control_drop(void)
{
    portENTER_CRITICAL(&control_lock);
    memset(&shared,0,sizeof shared);
    pending=(control_request_t){0};
    state_at=0;
    portEXIT_CRITICAL(&control_lock);
    memset(challenge,0,sizeof challenge);
    memset(&control_peer,0,sizeof control_peer);
}

static bool live_control(int64_t now)
{
    return bound && state_at && now-state_at<8000000 &&
        (shared.link==1 || (shared.link==2 && wireless && local_ip));
}

bool qg_link_state(qg_link_state_t *out)
{
    if(!out)return false;
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&control_lock);
    bool online=live_control(now);
    if(online)*out=shared;
    int64_t at=state_at;
    portEXIT_CRITICAL(&control_lock);
    if(!online){memset(out,0,sizeof *out);return false;}
    if((out->flags&QG_PLAYING) && out->dur && now>at){
        out->pos+=(uint32_t)((now-at)/1000000);
        if(out->pos>out->dur)out->pos=out->dur;
    }
    return true;
}

uint32_t qg_link_send(uint8_t id,uint32_t arg)
{
    int64_t now=esp_timer_get_time();
    uint32_t seq=0;
    portENTER_CRITICAL(&control_lock);
    if(!pending.seq && live_control(now) && next_control!=UINT32_MAX &&
       qg_control_arg(&shared,id,&arg,last_state)){
        seq=++next_control;
        pending=(control_request_t){.seq=seq,.id=id,.arg=arg,.start=now};
    }
    portEXIT_CRITICAL(&control_lock);
    return seq;
}

#ifdef QG_PULSE_TEST
void qg_link_test_tick(void)
{
    static int64_t next;
    int64_t now=esp_timer_get_time();
    if(now<next)return;
    portENTER_CRITICAL(&control_lock);
    unsigned flags=shared.flags;
    portEXIT_CRITICAL(&control_lock);
    if(flags&QG_BENCH){
        extern bool ui_sd_probe(unsigned id);
        if(ui_sd_probe(flags&QG_BENCH_PING?QG_CMD_PING:QG_CMD_PROBE))
            next=now+200000;
    }
}
#endif

// R messages must match both the authenticated challenge and the exact
// endpoint that supplied the state. Pending actions never migrate on failover.
static bool same_peer(const struct sockaddr_in *peer)
{
    if(!peer)return shared.link==1;
    return shared.link==2 && peer->sin_addr.s_addr==control_peer.sin_addr.s_addr &&
           peer->sin_port==control_peer.sin_port;
}

static void control_done(uint32_t seq,uint8_t status)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&control_lock);
    if(!seq || pending.seq!=seq){
        portEXIT_CRITICAL(&control_lock);
        return;
    }
    shared.ack_seq=seq;shared.ack_id=pending.id;
    shared.ack_status=status;shared.ack_us=(uint32_t)(now-pending.start);
    shared.revision=++revision;
    pending=(control_request_t){0};
    portEXIT_CRITICAL(&control_lock);
#ifdef QG_PULSE_TEST
    if(shared.ack_id==QG_CMD_PROBE || shared.ack_id==QG_CMD_PING){
        char line[70];
        snprintf(line,sizeof line,"QGB1 %" PRIu32 " %u %" PRIu32 "\n",seq,(unsigned)status,shared.ack_us);
        respond(shared.link==2?&control_peer:NULL,line);
    }
#endif
}

static void control_receive(char *data,const struct sockaddr_in *peer)
{
    qg_control_frame_t frame;
    if(!qg_parse_control(data,sid,&frame))goto done;
    qg_link_state_t *s=&frame.value;
    if(frame.reply){
        if(!strcmp(frame.challenge,challenge) && same_peer(peer))
            control_done((uint32_t)frame.seq,s->ack_status);
        goto done;
    }
    if(frame.seq<=last_state)goto done;
#ifndef QG_PULSE_TEST
    s->flags&=~(QG_BENCH|QG_BENCH_PING);
#endif
    bool changed_route=!same_peer(peer) || strcmp(frame.challenge,challenge)!=0;
    s->link=peer?2:1;
    if(peer)control_peer=*peer;
    memcpy(challenge,frame.challenge,sizeof challenge);
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&control_lock);
    if(changed_route){
        pending=(control_request_t){0};
    }else{
        s->ack_id=shared.ack_id;s->ack_seq=shared.ack_seq;
        s->ack_status=shared.ack_status;s->ack_us=shared.ack_us;
    }
    if(s->notice[0] && (changed_route || strcmp(s->notice,shared.notice)))++notice_number;
    s->notice_seq=notice_number;
    s->revision=revision;
    if(changed_route || memcmp(s,&shared,sizeof *s))s->revision=++revision;
    shared=*s;
    state_at=now;last_state=frame.seq;
    portEXIT_CRITICAL(&control_lock);
    lan_until=peer&&fast_link()?now+5000000:0;
done:
    mbedtls_platform_zeroize(&frame,sizeof frame);
}

static bool send_control(const control_request_t *req)
{
    char payload[96],line[256];
    int n=snprintf(payload,sizeof payload,"C %s %" PRIu32 " %s %u %" PRIu32,
                   sid,req->seq,challenge,(unsigned)req->id,req->arg);
    if(n<=0 || n>=(int)sizeof payload)return false;
    uint8_t encrypted[12+sizeof payload+16];
    esp_fill_random(encrypted,12);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    int err=mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,secret,256);
    if(!err)err=mbedtls_gcm_crypt_and_tag(&g,MBEDTLS_GCM_ENCRYPT,n,encrypted,12,NULL,0,
                        (const uint8_t*)payload,encrypted+12,16,encrypted+12+n);
    mbedtls_gcm_free(&g);
    mbedtls_platform_zeroize(payload,sizeof payload);
    if(err)return false;
    static const char digits[]="0123456789abcdef";
    memcpy(line,"QGX1 ",5);
    size_t off=5;
    for(int i=0;i<n+28;i++){
        line[off++]=digits[encrypted[i]>>4];line[off++]=digits[encrypted[i]&15];
    }
    line[off++]='\n';line[off]=0;
    respond(shared.link==2?&control_peer:NULL,line);
    return true;
}

static void control_poll(void)
{
    if(!state_at)return;
    int64_t now=esp_timer_get_time();
    if(!live_control(now)){control_drop();return;}
    portENTER_CRITICAL(&control_lock);
    control_request_t req=pending;
    bool send=req.seq && req.attempts<3 && now-req.start>=500000*req.attempts;
    if(send)pending.attempts++;
    portEXIT_CRITICAL(&control_lock);
    if(!req.seq)return;
    if(now-req.start>=2500000)control_done(req.seq,QG_ACK_TIMEOUT);
    else if(send){
        if(shared.flags&QG_LOCKED)control_done(req.seq,QG_ACK_LOCKED);
        else if(!(shared.flags&(QG_CONTROL|QG_BENCH)))control_done(req.seq,QG_ACK_DISABLED);
        else if(!send_control(&req))control_done(req.seq,QG_ACK_FAILED);
    }
}
