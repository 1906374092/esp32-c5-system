#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static const uint8_t portal_dns_ip[4]={192,168,4,1};

// Answer one uncompressed IN question in place. Return NODATA for AAAA/HTTPS
// and use zero TTL so the phone can resolve real names when it leaves the AP.
static size_t portal_dns_reply(uint8_t *p,size_t len,size_t capacity)
{
    if(len<17 || len>capacity || (p[2]&0xfe) || (p[3]&0xcf) ||
       p[4] || p[5]!=1 || p[6] || p[7] || p[8] || p[9] || p[10] || p[11]>1) return 0;
    size_t pos=12;
    while(pos<len && p[pos]){
        if(p[pos]>63 || p[pos]>=len-pos) return 0;
        pos+=1+p[pos];
    }
    if(pos-12>=255 || len-pos<5 || p[pos+3] || p[pos+4]!=1) return 0;
    bool ipv4=!p[pos+1] && p[pos+2]==1;
    size_t end=pos+5;
    // A phone may append an EDNS OPT record. Do not echo its options.
    if(p[11]){
        if(len-end<11 || p[end] || p[end+1] || p[end+2]!=41 ||
           len-end-11!=((size_t)p[end+9]<<8 | p[end+10])) return 0;
    }else if(end!=len) return 0;
    static const uint8_t answer[]={0xc0,0x0c,0,1,0,1,0,0,0,0,0,4};
    if(ipv4 && capacity-end<sizeof answer+sizeof portal_dns_ip) return 0;
    p[2]|=0x84; // Response, authoritative, preserve recursion desired.
    p[3]=0;
    p[7]=ipv4;
    p[11]=0;
    if(!ipv4) return end;
    memcpy(p+end,answer,sizeof answer);
    memcpy(p+end+sizeof answer,portal_dns_ip,sizeof portal_dns_ip);
    return end+sizeof answer+sizeof portal_dns_ip;
}

#ifdef ESP_PLATFORM
#include "esp_netif.h"
#include "lwip/sockets.h"
#include <unistd.h>

// Owned by the network task. Never fall back to a wildcard listener.
static int portal_dns_fd=-1;
static void portal_dns_stop(void)
{
    if(portal_dns_fd>=0) close(portal_dns_fd);
    portal_dns_fd=-1;
}
static bool portal_dns_start(esp_netif_t *ap)
{
    portal_dns_stop();
    struct ifreq iface={0};
    esp_netif_ip_info_t info;
    if(!ap || !esp_netif_is_netif_up(ap) || esp_netif_get_ip_info(ap,&info)!=ESP_OK ||
       memcmp(&info.ip.addr,portal_dns_ip,sizeof portal_dns_ip) ||
       esp_netif_get_netif_impl_name(ap,iface.ifr_name)!=ESP_OK || !iface.ifr_name[0]) return false;
    struct sockaddr_in local={.sin_family=AF_INET,.sin_port=htons(53),.sin_addr.s_addr=info.ip.addr};
    int fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(fd<0) return false;
    if(setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,&iface,sizeof iface)<0 ||
       bind(fd,(struct sockaddr *)&local,sizeof local)<0){
        close(fd);
        return false;
    }
    portal_dns_fd=fd;
    return true;
}
static void portal_dns_poll(void)
{
    if(portal_dns_fd<0) return;
    uint8_t data[513]; // Reject oversized or truncated datagrams.
    for(int i=0;i<4;i++){
        struct sockaddr_in src={0};
        socklen_t addrlen=sizeof src;
        int n=recvfrom(portal_dns_fd,data,sizeof data,MSG_DONTWAIT,(struct sockaddr *)&src,&addrlen);
        if(n<0) break;
        const uint8_t *ip=(const uint8_t *)&src.sin_addr.s_addr;
        if(n>512 || !src.sin_port || memcmp(ip,portal_dns_ip,3) || ip[3]<2 || ip[3]==255) continue;
        size_t size=portal_dns_reply(data,(size_t)n,sizeof data);
        if(size) sendto(portal_dns_fd,data,size,MSG_DONTWAIT,(struct sockaddr *)&src,addrlen);
    }
}
#endif
