#include "qg_packages.h"
#ifdef ESP_PLATFORM
#include "qg_native.h"
#endif
_Static_assert(sizeof(qg_package_t)==366, "Preserve installed 0.7 packages");
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

EXT_RAM_BSS_ATTR qg_catalog_t qg_installed, qg_available;
static const char *const bundled[]={
    NULL,
    "QGA1|01|voice|小智|官方连续语音对话\n",
    "QGA1|02|agenda|日程|今天的安排与待办\n",
    "QGA1|03|focus|专注|专注计时与提示音\n",
    "QGA1|04|music|音乐|播放卡内的音乐\n",
    "QGA1|05|weather|天气|逐时和三日预报\n",
    NULL, // Settings always boots from the system image.
    "QGA1|07|camera|相机|拍照并保存到卡\n",
    "QGA1|08|photos|相册|浏览照片与设壁纸\n",
    "QGA1|09|cards|快捷指南|三个常用操作\n"
    "按住桌面图标，可调整位置。轻点底部横条回到桌面。\n"
    "从底部上滑打开最近任务。左右切换，上滑关闭应用。\n"
    "在应用库点可安装，选择应用。安装后可放到首页或替换图标。\n"
};
enum { BUNDLED=sizeof bundled/sizeof *bundled, MAX_BYTES=512 };
bool qg_package_field(char *dst, size_t cap, const char *v, size_t n)
{
    if(!n || n>=cap) return false;
    for(size_t i=0;i<n;){
        unsigned c=(unsigned char)v[i++];
        if(c<32 || c==127 || c=='|') return false;
        if(c<128) continue;
        int extra=c<224?1:c<240?2:3;
        if(c<194 || c>244 || i+extra>n) return false;
        unsigned first=(unsigned char)v[i];
        if((c==224&&first<160)||(c==237&&first>=160)||(c==240&&first<144)||(c==244&&first>=144)) return false;
        while(extra--) if(((unsigned char)v[i++]&192)!=128) return false;
    }
    if(dst){memcpy(dst,v,n);dst[n]=0;}
    return true;
}
bool qg_package_parse(app_id_t id,const char *src,size_t length,qg_package_t *out)
{
    if(!src||!out||!id||id==APP_SETTINGS||id>SHELL_MAX_APPS||length<16||length>MAX_BYTES||
       memchr(src,0,length)||memcmp(src,"QGA1|",5)||src[5]!='0'+id/10||src[6]!='0'+id%10||src[7]!='|') return false;
    if(id<QG_FIRST_CARD){
        if(id>=BUNDLED || !bundled[id] || strlen(bundled[id])!=length || memcmp(src,bundled[id],length)) return false;
    }else if(memcmp(src+8,"cards|",6))return false;
    const char *end=src+length,*name=memchr(src+8,'|',length-8);
    if(!name) return false;
    name++;
    const char *summary=memchr(name,'|',end-name);
    if(!summary) return false;
    qg_package_t v={.abi=1,.id=id,.route=id<QG_FIRST_CARD?id:QG_CARD_ROUTE};
    if(!qg_package_field(v.name,sizeof v.name,name,summary-name))return false;
    if(id>=QG_FIRST_CARD && !strcmp(v.name,"设置"))return false;
    const char *p=summary+1;
    for(int row=0;p<end;row++){
        const char *nl=memchr(p,'\n',end-p);
        size_t len=(nl?nl:end)-p;
        if(len && p[len-1]=='\r')len--;
        if(!row){if(!qg_package_field(v.description,sizeof v.description,p,len))return false;}
        else{
            if(row>QG_CARD_PAGES||!qg_package_field(v.pages[row-1],sizeof v.pages[0],p,len))return false;
            v.count++;
        }
        if(!nl)break;
        p=nl+1;
    }
    if(!v.description[0] || (id>=QG_FIRST_CARD && !v.count)) return false;
    *out=v;return true;
}
bool qg_package_valid(app_id_t id,const qg_package_t *p)
{
    if(!p||!id||id>SHELL_MAX_APPS||p->abi!=1||p->id!=id||id==APP_SETTINGS)return false;
    if(id<QG_FIRST_CARD){
        qg_package_t trusted;
        return qg_package_parse(id,bundled[id],strlen(bundled[id]),&trusted) &&
            !memcmp(p,&trusted,sizeof trusted);
    }
    if(!qg_package_field(NULL,sizeof p->name,p->name,strnlen(p->name,sizeof p->name)) ||
       !strcmp(p->name,"设置") || !qg_package_field(NULL,sizeof p->description,p->description,strnlen(p->description,sizeof p->description)))return false;
    if(p->route==QG_NATIVE_ROUTE)return id>=10 && !p->count &&
        memcmp(p->native.version,(uint8_t[4]){0},4)!=0 && memcmp(p->native.digest,(uint8_t[32]){0},32)!=0;
    if(p->route!=QG_CARD_ROUTE || !p->count || p->count>QG_CARD_PAGES)return false;
    for(int i=0;i<p->count;i++)if(!qg_package_field(NULL,sizeof p->pages[i],p->pages[i],strnlen(p->pages[i],sizeof p->pages[i])))return false;
    return true;
}
void qg_catalog_defaults(qg_catalog_t *out,bool include_cards)
{
    memset(out,0,sizeof *out);
    if(!include_cards)out->mask=QG_APP_BIT(APP_SETTINGS);
    for(int i=1;i<BUNDLED;i++)
        if(bundled[i]&&(include_cards||i<QG_FIRST_CARD)&&qg_package_parse(i,bundled[i],strlen(bundled[i]),&out->item[i]))
            out->mask|=QG_APP_BIT(i);
}
static bool package_path(char *path,size_t n,const char *base,int id)
{
    int written=snprintf(path,n,"%s/QGApps/V1/%02d.qga",base,id);
    return written>0 && (size_t)written<n;
}
bool qg_native_path(char *path,size_t n,const char *base,app_id_t id)
{
    int written=snprintf(path,n,"%s/QGApps/V1/%02u.qapp",base,(unsigned)id);
    return id>=10 && id<=SHELL_MAX_APPS && written>0 && (size_t)written<n;
}
#ifdef ESP_PLATFORM
static bool read_native(const char *path,app_id_t id,qg_package_t *pkg)
{
    qg_native_info_t info;
    if(!qg_native_probe(path,id,&info))return false;
    *pkg=(qg_package_t){.abi=1,.id=id,.route=QG_NATIVE_ROUTE};
    memcpy(pkg->native.digest,info.digest,32);
    memcpy(pkg->native.version,&info.version,4);
    memcpy(pkg->name,info.name,sizeof pkg->name);
    memcpy(pkg->description,info.description,sizeof pkg->description);
    return qg_package_valid(id,pkg);
}
#endif
static bool read_pack(const char *path,int id,qg_package_t *p)
{
    char bytes[MAX_BYTES+1];
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    size_t n=fread(bytes,1,sizeof bytes,f);
    bool ok=!ferror(f)&&feof(f);
    return !fclose(f)&&ok&&qg_package_parse(id,bytes,n,p);
}
bool qg_package_check(const char *base,app_id_t id,const qg_package_t *expected)
{
    char path[128];qg_package_t fresh;
#ifdef ESP_PLATFORM
    if(expected && expected->route==QG_NATIVE_ROUTE)
        return qg_native_path(path,sizeof path,base,id)&&read_native(path,id,&fresh)&&
               !memcmp(&fresh,expected,sizeof fresh);
#endif
    return expected&&package_path(path,sizeof path,base,id)&&read_pack(path,id,&fresh)&&
        !memcmp(&fresh,expected,sizeof fresh);
}
static bool seed(const char *path,const char *data)
{
    char tmp[144];
    snprintf(tmp,sizeof tmp,"%s.part",path);
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0 && errno==EEXIST){
        // Preserve stale files left by power loss, and complete via another slot.
        snprintf(tmp,sizeof tmp,"%s.next",path);
        fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    }
    if(fd<0)return false;
    size_t size=strlen(data);
    bool ok=write(fd,data,size)==(ssize_t)size && !fsync(fd);
    if(close(fd)!=0)ok=false;
    struct stat st;
    if(ok && stat(path,&st)!=0 && errno==ENOENT && !rename(tmp,path))return true;
    unlink(tmp);
    return false;
}
bool qg_catalog_scan(const char *base,qg_catalog_t *out)
{
    memset(out,0,sizeof *out);
    char path[128];
    if(strlen(base)>96)return false;
    snprintf(path,sizeof path,"%s/QGApps",base);
    if(mkdir(path,0755)!=0 && errno!=EEXIST)return false;
    strcat(path,"/V1");
    if(mkdir(path,0755)!=0 && errno!=EEXIST)return false;
    // A fixed set of names bounds work even on a card with many unrelated files.
    for(int i=1;i<=SHELL_MAX_APPS;i++){
        if(i==APP_SETTINGS||!package_path(path,sizeof path,base,i))continue;
        struct stat st;
        if(stat(path,&st)!=0){
            if(errno!=ENOENT){out->rejected|=QG_APP_BIT(i); continue;}
            if(i>=BUNDLED||!bundled[i])continue;
            if(!seed(path,bundled[i])){out->rejected|=QG_APP_BIT(i);continue;}
        }else if(!S_ISREG(st.st_mode)){out->rejected|=QG_APP_BIT(i);continue;}
        if(read_pack(path,i,&out->item[i]))out->mask|=QG_APP_BIT(i);
        else out->rejected|=QG_APP_BIT(i);
    }
#ifdef ESP_PLATFORM
    for(app_id_t i=10;i<=SHELL_MAX_APPS;++i){
        struct stat st;
        if(!qg_native_path(path,sizeof path,base,i))continue;
        if(stat(path,&st)!=0){if(errno!=ENOENT)out->rejected|=QG_APP_BIT(i);continue;}
        // A conflicting card and native app never silently change identity.
        if(((out->mask|out->rejected)&QG_APP_BIT(i)) || !S_ISREG(st.st_mode) ||
           !read_native(path,i,&out->item[i])){
            out->rejected|=QG_APP_BIT(i);
            out->mask&=~QG_APP_BIT(i);
            memset(&out->item[i],0,sizeof out->item[i]);
        }else out->mask|=QG_APP_BIT(i);
    }
#endif
    return out->mask!=0;
}
