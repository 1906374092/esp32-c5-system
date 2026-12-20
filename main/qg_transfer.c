// Local file exchange. The HTTP server task streams one request at a time.
// All paths are rooted at the mounted TF volume. Never accept a host/VFS path.
#include "qg_transfer.h"
#include "cJSON.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define TRANSFER_ROOT "/sdcard"
#define file_info stat
#else
// FatFs cannot contain symbolic links. Refuse them in the POSIX test fixture.
#define file_info lstat
#endif

// ESP-IDF FAT VFS prepends the drive in a FILENAME_MAX-sized buffer.
enum { CARD_PATH=1023, NAME_BYTES=255, PATH_BYTES=sizeof(TRANSFER_ROOT)+CARD_PATH,
       LEGACY_NAME=150,
       PAGE=20, CHUNK=8192, UPLOAD_MAX=32*1024*1024 };
#ifdef ESP_PLATFORM
_Static_assert(CARD_PATH < FILENAME_MAX,"check FAT VFS path capacity");
#endif
static const char inbox[]=TRANSFER_ROOT "/QGTransfer";
static const char music[]=TRANSFER_ROOT "/music";
static const char photo[]=TRANSFER_ROOT "/photo";
typedef struct {
    const char *bucket; // 0.10.0 query aliases, also used by the diagnostic client
    char folder[PATH_BYTES];
    char name[NAME_BYTES+1];
    unsigned offset;
} selection_t;

static bool active(int64_t deadline)
{
    return qg_transfer_active() && esp_timer_get_time()<deadline;
}
static esp_err_t json(httpd_req_t *r,const char *body)
{
    httpd_resp_set_type(r,"application/json; charset=utf-8");
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    return httpd_resp_sendstr(r,body);
}
static esp_err_t problem(httpd_req_t *r,const char *status,const char *message)
{
    // Messages are fixed strings. Do not reflect filenames or request content.
    char body[176];
    snprintf(body,sizeof body,"{\"error\":\"%s\"}",message);
    httpd_resp_set_status(r,status);
    esp_err_t rc=json(r,body);
    // Never spend a session draining an oversized or interrupted POST body.
    return r->content_len ? ESP_FAIL : rc;
}
static esp_err_t invalid(httpd_req_t *r)
{
    return problem(r,"400 Bad Request","目录或名称无效，请检查路径长度和特殊字符");
}
static esp_err_t unavailable(httpd_req_t *r)
{
    return problem(r,"503 Service Unavailable","请检查 TF 卡、剩余空间和管理连接");
}
static esp_err_t conflict(httpd_req_t *r)
{
    return problem(r,"409 Conflict","已有同名文件或文件夹，请更名后重试");
}

static int digit(unsigned char c)
{
    if(c>='0' && c<='9')return c-'0';
    if(c>='a' && c<='f')return c-'a'+10;
    if(c>='A' && c<='F')return c-'A'+10;
    return -1;
}
static bool decode(char *out,const char *s,size_t n,size_t limit,bool form)
{
    size_t used=0;
    for(size_t i=0;i<n;i++){
        unsigned char c=s[i];
        if(c=='%'){
            if(n-i<3)return false;
            int hi=digit(s[i+1]),lo=digit(s[i+2]);
            if(hi<0 || lo<0)return false;
            c=(hi<<4)|lo;
            i+=2;
        }else if(form && c=='+')c=' ';
        if(!c || used==limit)return false;
        out[used++]=(char)c;
    }
    out[used]=0;
    return used>0;
}
static bool valid_name(const char *dir,const char *name)
{
    size_t n=strlen(name);
    if(!n || n>NAME_BYTES || (dir && (n>LEGACY_NAME || *name=='.' || *name==' ')) ||
       name[n-1]=='.' || name[n-1]==' ' || strpbrk(name,"/\\:\"*?<>|"))return false;
    // Reject malformed UTF-8, overlong encodings, surrogate code points and controls.
    const unsigned char *p=(const unsigned char*)name;
    while(*p){
        unsigned c=*p++;
        if(c<32 || c==127)return false;
        if(c<128)continue;
        if(c<0xc2 || c>0xf4 || (c==0xe0 && *p<0xa0) || (c==0xed && *p>=0xa0) ||
           (c==0xf0 && *p<0x90) || (c==0xf4 && *p>=0x90))return false;
        int tail=c<0xe0?1:(c<0xf0?2:3);
        while(tail--)if((*p++&0xc0)!=0x80)return false;
    }
    if(!dir || dir==inbox)return true;
    const char *ext=strrchr(name,'.');
    return ext && (dir==music ? !strcasecmp(ext,".mp3") :
                   !strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg"));
}
// X-QG-Path is a single percent-encoded absolute path within the card.
// Decode once, then validate every component, including parent directories.
static bool card_path(httpd_req_t *r,selection_t *f,size_t length,bool listing)
{
    if(length>3*CARD_PATH)return false;
    char *raw=malloc(length+1);
    if(!raw)return false;
    char *path=f->folder+strlen(TRANSFER_ROOT);
    memcpy(f->folder,TRANSFER_ROOT,strlen(TRANSFER_ROOT));
    bool ok=httpd_req_get_hdr_value_str(r,"X-QG-Path",raw,length+1)==ESP_OK &&
        decode(path,raw,length,CARD_PATH,false);
    free(raw);
    if(!ok || path[0]!='/')return false;
    if(!path[1]){*path=0;return listing;}
    for(char *part=path+1;;){
        char *slash=strchr(part,'/');
        if(slash)*slash=0;
        if(!valid_name(NULL,part))return false;
        if(!slash){
            if(!listing){
                memcpy(f->name,part,strlen(part)+1);
                part[-1]=0;
            }
            return true;
        }
        *slash='/';part=slash+1;
    }
}
static bool select_file(httpd_req_t *r,selection_t *f,bool listing)
{
    size_t len=httpd_req_get_hdr_value_len(r,"X-QG-Path");
    if(len && !card_path(r,f,len,listing))return false;
    const char *s=strchr(r->uri,'?');
    if(!s)return len!=0;
    bool offset=false;
    for(s++;*s;){
        size_t n=strcspn(s,"&");
        if(!len && !f->bucket && n==9 && !memcmp(s,"dir=",4)){
            if(!memcmp(s+4,"inbox",5))f->bucket=inbox;
            else if(!memcmp(s+4,"music",5))f->bucket=music;
            else if(!memcmp(s+4,"photo",5))f->bucket=photo;
            else return false;
            strcpy(f->folder,f->bucket);
        }else if(listing && !offset && n>=8 && n<=12 && !memcmp(s,"offset=",7)){
            for(size_t i=7;i<n;i++){
                if(s[i]<'0' || s[i]>'9')return false;
                f->offset=10*f->offset+(s[i]-'0');
            }
            offset=true;
        }else if(!len && !listing && !*f->name && n>5 && !memcmp(s,"name=",5)){
            if(!decode(f->name,s+5,n-5,LEGACY_NAME,true))return false;
        }else return false;
        s+=n;
        if(*s)s++;
    }
    return len || (f->bucket && (listing || valid_name(f->bucket,f->name)));
}
static bool directory_ok(selection_t *f,bool create)
{
    // The mounted FAT root can be opened but f_stat("/") is unsupported.
    // Check each parent independently in the POSIX fixture to reject symlinks.
    char *end=f->folder+strlen(TRANSFER_ROOT);
    while(*end){
        char *next=strchr(end+1,'/');
        if(next)*next=0;
        struct stat st;
        bool ok=file_info(f->folder,&st)==0;
        if(!ok && create && f->bucket && !next && errno==ENOENT &&
           (!mkdir(f->folder,0775) || errno==EEXIST))ok=file_info(f->folder,&st)==0;
        if(next)*next='/';
        if(!ok || !S_ISDIR(st.st_mode))return false;
        if(!next)break;
        end=next;
    }
    return true;
}
static bool join(char *path,const char *folder,const char *name)
{
    int n=snprintf(path,PATH_BYTES,"%s/%s",folder,name);
    return n>0 && n<PATH_BYTES;
}

esp_err_t qg_transfer_list(httpd_req_t *r)
{
    selection_t f={0};
    if(!select_file(r,&f,true))return invalid(r);
    const int64_t until=esp_timer_get_time()+15000000;
    if(!active(until))return unavailable(r);
    if(!directory_ok(&f,false)){
        if(f.bucket && errno==ENOENT)return json(r,"{\"files\":[],\"more\":false,\"next\":0}");
        return problem(r,"404 Not Found","找不到文件夹，请返回上一级刷新");
    }
    cJSON *root=cJSON_CreateObject(),*files=root?cJSON_AddArrayToObject(root,"files"):NULL;
    unsigned seen=0,count=0,visited=0;
    bool valid=files!=NULL,more=false;
    // Directories first across page boundaries. A second streaming pass avoids
    // allocating a complete index for a card with thousands of files.
    for(int pass=f.bucket?1:0;pass<2 && valid && !more;pass++){
        DIR *dir=opendir(f.folder);
        if(!dir){valid=false;break;}
        while(valid){
            if(!active(until)){valid=false;break;}
            if(++visited%32==0)vTaskDelay(1);
            errno=0;
            struct dirent *e=readdir(dir);
            if(!e){valid=!errno;break;}
            bool folder=e->d_type==DT_DIR;
            if(e->d_type!=(pass?DT_REG:DT_DIR) || !valid_name(f.bucket,e->d_name))continue;
            if(seen++<f.offset)continue;
            if(count>=PAGE){more=true;break;}
            char path[PATH_BYTES];
            struct stat st={0};
            if(!folder && join(path,f.folder,e->d_name) &&
               (file_info(path,&st) || !S_ISREG(st.st_mode))){valid=false;break;}
            cJSON *entry=cJSON_CreateObject();
            if(!entry || !cJSON_AddItemToArray(files,entry)){cJSON_Delete(entry);valid=false;break;}
            valid=cJSON_AddStringToObject(entry,"name",e->d_name) &&
                  cJSON_AddBoolToObject(entry,"dir",folder) && cJSON_AddNumberToObject(entry,"size",st.st_size);
            count++;
        }
        if(closedir(dir))valid=false;
    }
    char *body=valid && cJSON_AddBoolToObject(root,"more",more) &&
        cJSON_AddNumberToObject(root,"next",f.offset+count)?cJSON_PrintUnformatted(root):NULL;
    cJSON_Delete(root);
    if(!body)return unavailable(r);
    esp_err_t rc=json(r,body);
    cJSON_free(body);
    return rc;
}

esp_err_t qg_transfer_mkdir(httpd_req_t *r)
{
    selection_t f={0};
    char path[PATH_BYTES];
    if(r->content_len || !select_file(r,&f,false) || f.bucket || !join(path,f.folder,f.name))return invalid(r);
    if(!directory_ok(&f,false) || !qg_transfer_active())return unavailable(r);
    struct stat st;
    if(!file_info(path,&st))return conflict(r);
    if(errno!=ENOENT)return unavailable(r);
    if(!mkdir(path,0775))return json(r,"{\"ok\":true}");
    return errno==EEXIST?conflict(r):unavailable(r);
}

esp_err_t qg_transfer_upload(httpd_req_t *r,bool *photo_changed)
{
    if(photo_changed)*photo_changed=false;
    selection_t f={0};
    if(!select_file(r,&f,false))return invalid(r);
    if(r->content_len>UPLOAD_MAX)
        return problem(r,"413 Payload Too Large","单个文件不能超过 32 MiB");
    const int64_t until=esp_timer_get_time()+INT64_C(300000000);
    if(!active(until) || !directory_ok(&f,true))return unavailable(r);
    char path[PATH_BYTES],tmp[sizeof(TRANSFER_ROOT)+32];
    if(!join(path,f.folder,f.name))return invalid(r);
    struct stat st;
    if(!file_info(path,&st))return conflict(r);
    if(errno!=ENOENT)return unavailable(r);
    // Same-volume rename works even if the destination folder is near the VFS path limit.
    snprintf(tmp,sizeof tmp,TRANSFER_ROOT "/.qg-%016" PRIx64 ".tmp",(uint64_t)esp_timer_get_time());
    char *data=malloc(CHUNK);
    if(!data)return unavailable(r);
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0){free(data);return unavailable(r);}
    size_t left=r->content_len;
    bool ok=true;
    while(left && ok){
        size_t size=left<CHUNK?left:CHUNK,used=0;
        while(used<size && active(until)){
            int n=httpd_req_recv(r,data+used,size-used);
            if(n<=0)break;
            used+=(size_t)n;
        }
        ok=used==size && active(until) && write(fd,data,size)==(ssize_t)size;
        if(ok)left-=size;
    }
    free(data);
    if(ok)ok=fsync(fd)==0;
    if(close(fd))ok=false;
    bool duplicate=false;
    if(ok && active(until)){
        // FatFs rename fails on an existing destination. Check first as well
        // to handle a late collision without replacing anything on POSIX.
        if(!file_info(path,&st))duplicate=true;
        else if(errno==ENOENT){
            if(!rename(tmp,path)){
                if(photo_changed)*photo_changed=!strcasecmp(f.folder,photo);
                return json(r,"{\"ok\":true}");
            }
            duplicate=errno==EEXIST;
        }
    }
    unlink(tmp);
    return duplicate?conflict(r):unavailable(r);
}

// Match the exact visible long filename; don't expose hidden FAT short aliases.
static bool visible(const selection_t *f,int64_t until)
{
    DIR *dir=opendir(f->folder);
    if(!dir)return false;
    bool found=false;
    unsigned count=0;
    while(active(until)){
        struct dirent *e=readdir(dir);
        if(!e)break;
        if(!strcmp(e->d_name,f->name)){found=e->d_type==DT_REG;break;}
        if(++count%32==0)vTaskDelay(1);
    }
    closedir(dir);
    return found;
}
esp_err_t qg_transfer_download(httpd_req_t *r)
{
    selection_t f={0};
    if(!select_file(r,&f,false))return invalid(r);
    const int64_t until=esp_timer_get_time()+INT64_C(300000000);
    if(!active(until) || !directory_ok(&f,false) || !visible(&f,until))
        return problem(r,"404 Not Found","文件不存在或连接已结束");
    char path[PATH_BYTES];
    if(!join(path,f.folder,f.name))return invalid(r);
    struct stat st;
    if(file_info(path,&st) || !S_ISREG(st.st_mode) || st.st_size<0)return unavailable(r);
    char *data=malloc(CHUNK);
    if(!data)return unavailable(r);
    int fd=open(path,O_RDONLY);
    if(fd<0){free(data);return unavailable(r);}
    httpd_resp_set_type(r,"application/octet-stream");
    httpd_resp_set_hdr(r,"Content-Disposition","attachment");
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    httpd_resp_set_hdr(r,"X-Content-Type-Options","nosniff");
    off_t left=st.st_size;
    bool ok=true;
    while(left && ok){
        size_t want=left<CHUNK?(size_t)left:CHUNK;
        ssize_t n=active(until)?read(fd,data,want):-1;
        ok=n>0 && active(until) && httpd_resp_send_chunk(r,data,n)==ESP_OK;
        if(ok)left-=n;
    }
    if(close(fd))ok=false;
    free(data);
    // Never terminate a broken stream with a valid zero chunk.
    return ok && active(until)?httpd_resp_send_chunk(r,NULL,0):ESP_FAIL;
}
