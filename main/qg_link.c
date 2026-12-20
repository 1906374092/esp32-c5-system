// USB onboarding, authenticated local telemetry and outbound shortcut controls.
#include "qg_link.h"
#include "qg_control_wire.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <string.h>

typedef struct {
    uint64_t seq;
    int64_t start;
    struct sockaddr_in peer;
    uint8_t link,app;
    uint32_t usec;
    bool displayed;
} receipt_t;
typedef struct { receipt_t receipt; qg_sample_t value; } frame_t;
_Static_assert(sizeof(qg_sample_t)==45*sizeof(uint32_t),"v1 wire layout");
static QueueHandle_t inbox,acks;
static receipt_t current;
static atomic_uint front,command,local_ip;
static atomic_bool bound,wireless,asking;
static nvs_handle_t cfg;
static uint8_t secret[32], offer[32];
static char sid[17],tag[17];
static uint64_t previous;
#ifdef QG_PULSE_TEST
static atomic_uint accepted;
unsigned qg_test_packets(void){return accepted;}
#endif
static int64_t deadline,lan_until;
static int sock=-1;
enum { MAX_LINE=1410, PORT=41015 };
static EXT_RAM_BSS_ATTR char serial_line[MAX_LINE+1], udp_line[MAX_LINE+1];
static EXT_RAM_BSS_ATTR uint8_t raw[650+28],plain[650+1];
static void respond(const struct sockaddr_in *peer,const char *line);
#include "qg_control.inc"

bool qg_link_pending(void){return asking;}
bool qg_link_paired(void){return bound;}
bool qg_link_wifi(void){return wireless;}
void qg_link_action(int action){command=action;}
void qg_link_page(uint8_t app,const char *ip)
{
    front=app;
    static char last[16];
    if(strcmp(ip,last)){
        snprintf(last,sizeof last,"%s",ip);
        local_ip=ip[0]?inet_addr(last):0;
    }
}
bool qg_link_fetch(qg_sample_t *value,uint8_t *link)
{
    frame_t f;
    if(!inbox || !xQueueReceive(inbox,&f,0))return false;
    current=f.receipt;
    *value=f.value;
    *link=current.link;
    return true;
}
void qg_link_finish(bool displayed)
{
    if(!current.seq)return;
    current.usec=(uint32_t)(esp_timer_get_time()-current.start);
    current.displayed=displayed;
    xQueueSend(acks,&current,0);
    current.seq=0;
}
static void reset_session(void)
{
    uint8_t rnd[8],digest[32];
    esp_fill_random(rnd,sizeof rnd);
    for(int i=0;i<8;i++)snprintf(sid+2*i,3,"%02x",rnd[i]);
    previous=0;last_state=0;
    control_drop();
    strcpy(tag,"0");
    if(bound && mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
            secret,32,(uint8_t*)sid,16,digest)==0)
        for(int i=0;i<8;i++)snprintf(tag+2*i,3,"%02x",digest[i]);
    mbedtls_platform_zeroize(digest,sizeof digest);
}
static void respond(const struct sockaddr_in *peer,const char *line)
{
    if(peer){
        if(sock>=0 && wireless)sendto(sock,line,strlen(line),MSG_DONTWAIT,(const struct sockaddr*)peer,sizeof(*peer));
    }else{
        // Keep the installed console writer for complete, non-interleaved lines.
        printf("%s",line);
        fflush(stdout);
    }
}
static bool parse_data(char *p,frame_t *f)
{
    if(strncmp(p,"D ",2)||strncmp(p+2,sid,16)||p[18]!=' ')return false;
    p+=19;
    if(*p<'0'||*p>'9')return false;
    char *end=NULL;
    uint64_t seq=strtoull(p,&end,10);
    if(!seq || seq<=previous || seq>=UINT64_C(10000000000000000) || *end!=' ')return false;
    uint32_t data[45];
    for(size_t i=0;i<45;i++){
        p=end+1;
        if(*p<'0'||*p>'9')return false;
        uint64_t n=strtoull(p,&end,10);
        if(n>UINT32_MAX || *end!=(i==44?0:' '))return false;
        data[i]=n;
    }
    memcpy(&f->value,data,sizeof data);
    f->receipt.seq=seq;
    previous=seq;
    return true;
}
static void receive_data(const char *text,size_t size,const struct sockaddr_in *peer,bool control)
{
    if(!bound || (size&1) || size<2*(28+20) || size>sizeof(raw)*2)return;
    size_t n=size/2-28;
    if(!decode(raw,text,size/2))return;
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    int err=mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,secret,256);
    if(!err)err=mbedtls_gcm_auth_decrypt(&g,n,raw,12,NULL,0,raw+12+n,16,raw+12,plain);
    mbedtls_gcm_free(&g);
    if(err)return;
    plain[n]=0;
    frame_t f={0};
    f.receipt.start=esp_timer_get_time();
    if(!memchr(plain,0,n)&&control){
        control_receive((char*)plain,peer);
    }else if(!control&&!memchr(plain,0,n)&&parse_data((char*)plain,&f)){
        if((f.value.flags&2) && !(shared.flags&QG_LOCKED))control_drop();
        f.receipt.link=peer?2:1;
        f.receipt.app=front;
        // Only authenticated, foreground wireless samples may request low latency.
        lan_until=peer && fast_link() ? f.receipt.start+5000000 : 0;
        if(peer)f.receipt.peer=*peer;
        xQueueOverwrite(inbox,&f);
#ifdef QG_PULSE_TEST
        accepted++;
#endif
    }
    mbedtls_platform_zeroize(plain,n);
}
#ifdef QG_PULSE_TEST
static atomic_int labcmd;
int qg_link_test_cmd(void)
{
    // Run probes in the same task and submission path as a touch event.
    qg_link_test_tick();
    return atomic_exchange(&labcmd,0);
}
#endif
static void message(char *text,const struct sockaddr_in *peer)
{
    size_t n=strlen(text);
    if(!strcmp(text,"QG?1")){
        char line[116],ip[16];
        struct in_addr addr={.s_addr=local_ip};
        inet_ntop(AF_INET,&addr,ip,sizeof ip);
        snprintf(line,sizeof line,"QG!1 %s %d %u %s %s\n",sid,bound?1:0,(unsigned)front,ip,tag);
        respond(peer,line);
    }else if(!strncmp(text,"QGD1 ",5)||!strncmp(text,"QGX1 ",5)){
        receive_data(text+5,n-5,peer,text[2]=='X');
    }else if(!peer && !bound && !asking && n==69 && !strncmp(text,"QGP1 ",5)){
        if(decode(offer,text+5,32)){
            deadline=esp_timer_get_time()+30000000;
            asking=true;
        }
#ifdef QG_PULSE_TEST
    }else if(!peer && !strncmp(text,"QGT1 ",5)){
        labcmd=atoi(text+5);
#endif
    }
}
static void pairing(void)
{
    unsigned cmd=atomic_exchange(&command,0);
    if(asking && (cmd==LINK_CANCEL || cmd==LINK_APPROVE || esp_timer_get_time()>=deadline)){
        if(cmd==LINK_APPROVE && esp_timer_get_time()<deadline && !bound &&
           nvs_set_blob(cfg,"mac",offer,sizeof offer)==ESP_OK && nvs_commit(cfg)==ESP_OK){
            memcpy(secret,offer,sizeof secret);
            bound=true;
            reset_session();
        }
        mbedtls_platform_zeroize(offer,sizeof offer);
        asking=false;
    }else if(bound && cmd==LINK_FORGET){
        if(nvs_erase_key(cfg,"mac")==ESP_OK && nvs_set_u8(cfg,"lan",0)==ESP_OK && nvs_commit(cfg)==ESP_OK){
            bound=false;wireless=false;
            mbedtls_platform_zeroize(secret,sizeof secret);
            xQueueReset(inbox);
            reset_session();
        }
    }else if(bound && cmd==LINK_TOGGLE){
        if(nvs_set_u8(cfg,"lan",!wireless)==ESP_OK && nvs_commit(cfg)==ESP_OK)wireless=!wireless;
    }
}
static void network(void)
{
    static uint32_t listening;
    static int64_t retry,last;
    static wifi_ps_type_t saved_ps;
    static bool boosted;
    uint32_t ip=bound&&wireless?local_ip:0;
    int64_t now=esp_timer_get_time();
    if(!ip||!fast_link())lan_until=0;
    if(now<lan_until && !boosted){
        if(esp_wifi_get_ps(&saved_ps)==ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK)
            boosted=true;
        else lan_until=0;
    }else if(now>=lan_until && boosted){
        esp_wifi_set_ps(saved_ps);
        boosted=false;
    }
    if(sock>=0 && ip!=listening){close(sock);sock=-1;}
    if(!ip)return;
    if(sock<0){
        if(now<retry)return;
        retry=now+2000000;
        sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if(sock<0)return;
        struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(PORT),.sin_addr.s_addr=INADDR_ANY};
        if(bind(sock,(struct sockaddr*)&addr,sizeof addr)!=0){close(sock);sock=-1;return;}
        listening=ip;
    }
    if(now-last<3000)return;
    last=now;
    struct sockaddr_in peer;
    socklen_t len=sizeof peer;
    int n=recvfrom(sock,udp_line,MAX_LINE,MSG_DONTWAIT,(struct sockaddr*)&peer,&len);
    if(n<=0 || n>=MAX_LINE||memchr(udp_line,0,n))return;
    while(n && (udp_line[n-1]=='\n'||udp_line[n-1]=='\r'))--n;
    udp_line[n]=0;
    message(udp_line,&peer);
}
static void link_worker(void *arg)
{
    uint8_t buf[128];
    size_t pos=0;
    bool skip=false;
    reset_session();
    for(;;){
        pairing();
        network();
        control_poll();
        receipt_t a;
        while(xQueueReceive(acks,&a,0)){
            char reply[116];
            snprintf(reply,sizeof reply,"QGA1 %s %" PRIu64 " %u %u %d\n",sid,a.seq,(unsigned)a.app,
                    (unsigned)a.usec,a.displayed?0:1);
            respond(a.link==2?&a.peer:NULL,reply);
        }
        int n=usb_serial_jtag_read_bytes(buf,sizeof buf,pdMS_TO_TICKS(fast_link()?3:60));
        for(int i=0;i<n;i++){
            unsigned c=buf[i];
            if(c=='\n'){
                serial_line[pos]=0;
                if(pos&&!skip)message(serial_line,NULL);
                mbedtls_platform_zeroize(serial_line,pos);
                pos=0;skip=false;
            }else if(c!='\r'){
                if(c>=32&&c<=126&&pos<MAX_LINE)serial_line[pos++]=(char)c;
                else skip=true;
            }
        }
        mbedtls_platform_zeroize(buf,sizeof buf);
    }
}
void qg_link_init(void)
{
    if(nvs_open_from_partition("qg_prefs","qg_link",NVS_READWRITE,&cfg)!=ESP_OK)return;
    size_t n=sizeof secret;
    bound=nvs_get_blob(cfg,"mac",secret,&n)==ESP_OK&&n==sizeof secret;
    uint8_t lan=0;
    wireless=bound && nvs_get_u8(cfg,"lan",&lan)==ESP_OK && lan==1;
    inbox=xQueueCreate(1,sizeof(frame_t));acks=xQueueCreate(3,sizeof(receipt_t));
    usb_serial_jtag_driver_config_t d={.tx_buffer_size=256,.rx_buffer_size=3072};
    if(!acks || !inbox || usb_serial_jtag_driver_install(&d)!=ESP_OK ||
        xTaskCreate(link_worker,"qg_link",6144,NULL,4,NULL)!=pdPASS){
        ESP_LOGE("qg_link","link unavailable");
    }
}
