// HTTPD fixture with real files, fragmented reads, cancellation and broken sockets.
#include "esp_http_server.h"
#include "cJSON.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>

#define TRANSFER_ROOT "store"
static bool connected,close_on_chunk,closed;
static unsigned reads,stop_read,stall_read,break_read;
static int64_t clock_us;
static unsigned char sample[32791],response[sizeof(sample)+1];
static size_t offset,output;
static bool binary_type,attachment,nosniff;
static int64_t esp_timer_get_time(void){return clock_us;}
static void vTaskDelay(int n){clock_us+=n*1000;}
bool qg_transfer_active(void){return connected;}
static void httpd_resp_set_status(httpd_req_t *r,const char *status){r->status=atoi(status);}
static void httpd_resp_set_type(httpd_req_t *r,const char *type)
{
    (void)r;
    binary_type=!strcmp(type,"application/octet-stream");
}
static void httpd_resp_set_hdr(httpd_req_t *r,const char *key,const char *value)
{
    (void)r;
    if(!strcmp(key,"Content-Disposition"))attachment=!strcmp(value,"attachment");
    if(!strcmp(key,"X-Content-Type-Options"))nosniff=!strcmp(value,"nosniff");
}
static int httpd_resp_sendstr(httpd_req_t *r,const char *str)
{
    (void)r;
    output=strlen(str);
    assert(output<sizeof response);
    memcpy(response,str,output+1);
    return ESP_OK;
}
static int httpd_req_recv(httpd_req_t *r,char *data,size_t limit)
{
    reads++;
    if(reads==break_read)return -1;
    if(reads==stop_read)connected=false;
    if(reads==stall_read)clock_us+=INT64_C(300000001);
    size_t n=limit>233?233:limit;
    assert(limit<=8192 && offset+n<=r->content_len && offset+n<=sizeof sample);
    memcpy(data,sample+offset,n);
    offset+=n;
    return (int)n;
}
static int httpd_resp_send_chunk(httpd_req_t *r,const char *data,ssize_t n)
{
    (void)r;
    assert(n>=0 && n<=8192 && n+(ssize_t)output<=(ssize_t)sizeof sample);
    assert(binary_type && attachment && nosniff);
    if(!n){closed=true;return ESP_OK;}
    if(close_on_chunk)return ESP_FAIL;
    memcpy(response+output,data,(size_t)n);
    output+=(size_t)n;
    return ESP_OK;
}

#include "../main/qg_transfer.c"

static httpd_req_t req;
static httpd_req_t *start(const char *url,size_t size)
{
    req=(httpd_req_t){.uri=url,.content_len=size,.status=200};
    offset=output=reads=break_read=stop_read=stall_read=0;
    close_on_chunk=closed=binary_type=attachment=nosniff=false;
    connected=true;
    clock_us+=500;
    memset(response,0,sizeof response);
    return &req;
}
static void expect_error(int status)
{
    assert(req.status==status);
    cJSON *obj=cJSON_Parse((const char*)response);
    assert(obj && cJSON_IsString(cJSON_GetObjectItem(obj,"error")));
    cJSON_Delete(obj);
}
static void expect_list(const char *url,int count,int next,bool more)
{
    assert(qg_transfer_list(start(url,0))==ESP_OK && req.status==200);
    cJSON *obj=cJSON_Parse((const char*)response);
    assert(obj && cJSON_IsArray(cJSON_GetObjectItem(obj,"files")));
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(obj,"files"))==count);
    assert(cJSON_GetObjectItem(obj,"next")->valueint==next);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(obj,"more"))==more);
    cJSON_Delete(obj);
}
static void no_temps(void)
{
    const char *dirs[]={TRANSFER_ROOT,TRANSFER_ROOT "/QGTransfer"};
    for(size_t i=0;i<sizeof dirs/sizeof dirs[0];i++){
        DIR *dir=opendir(dirs[i]);
        assert(dir);
        struct dirent *e;
        while((e=readdir(dir)))assert(strncmp(e->d_name,".qg-",4));
        assert(!closedir(dir));
    }
}

static httpd_req_t *with_path(const char *url,const char *encoded,size_t bytes)
{
    httpd_req_t *request=start(url,bytes);
    request->path_header=encoded;
    return request;
}
static void directory(const char *encoded)
{
    assert(qg_transfer_mkdir(with_path("/m/mkdir",encoded,0))==ESP_OK && req.status==200);
    cJSON *reply=cJSON_Parse((const char*)response);
    assert(reply && cJSON_IsTrue(cJSON_GetObjectItem(reply,"ok")));
    cJSON_Delete(reply);
}
static cJSON *listing(const char *encoded,unsigned index)
{
    char url[80];
    snprintf(url,sizeof url,"/m/files?offset=%u",index);
    assert(qg_transfer_list(with_path(url,encoded,0))==ESP_OK && req.status==200);
    cJSON *obj=cJSON_Parse((const char*)response);
    cJSON *files=cJSON_GetObjectItem(obj,"files");
    assert(cJSON_IsArray(files));
    assert(cJSON_IsBool(cJSON_GetObjectItem(obj,"more")));
    assert(cJSON_GetObjectItem(obj,"next")->valueint==(int)index+cJSON_GetArraySize(files));
    cJSON *e;
    cJSON_ArrayForEach(e,files){
        cJSON *name=cJSON_GetObjectItem(e,"name");
        assert(cJSON_IsString(name) && strcmp(name->valuestring,".") && strcmp(name->valuestring,".."));
        assert(cJSON_IsBool(cJSON_GetObjectItem(e,"dir")));
        assert(cJSON_IsNumber(cJSON_GetObjectItem(e,"size")));
    }
    return obj;
}
static cJSON *entry_named(cJSON *obj,const char *name)
{
    cJSON *e;
    cJSON_ArrayForEach(e,cJSON_GetObjectItem(obj,"files")){
        if(!strcmp(cJSON_GetObjectItem(e,"name")->valuestring,name))return e;
    }
    return NULL;
}
static void round_trip(const char *encoded)
{
    assert(qg_transfer_upload(with_path("/m/put",encoded,sizeof sample),NULL)==ESP_OK && req.status==200);
    assert(offset==sizeof sample);
    qg_transfer_upload(with_path("/m/put",encoded,4),NULL);
    expect_error(409);
    assert(!reads);
    assert(qg_transfer_download(with_path("/m/get",encoded,0))==ESP_OK && req.status==200);
    assert(closed && output==sizeof sample && !memcmp(response,sample,sizeof sample));
}
static void tree_tests(void)
{
    const char *root="%2F";
    round_trip("%2Fnotes.txt");
    bool changed=false;
    assert(qg_transfer_upload(with_path("/m/put","%2Fphoto%2Fnew.jpg",3),&changed)==ESP_OK && changed);
    assert(qg_transfer_upload(with_path("/m/put","%2Fother.jpg",3),&changed)==ESP_OK && !changed);
    directory("%2F.photos");
    qg_transfer_mkdir(with_path("/m/mkdir","%2F.photos",0));expect_error(409);
    qg_transfer_mkdir(with_path("/m/mkdir","%2Fnotes.txt",0));expect_error(409);
    qg_transfer_upload(with_path("/m/put","%2F.photos",1),NULL);expect_error(409);
    cJSON *obj=listing(root,0);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(entry_named(obj,".photos"),"dir")));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(entry_named(obj,"notes.txt"),"dir")));
    assert(cJSON_GetObjectItem(entry_named(obj,"notes.txt"),"size")->valueint==(int)sizeof sample);
    cJSON_Delete(obj);

    // Match encodeURIComponent('/.photos/音乐 + 50%/.nested/这 + %.zip').
    const char *album="%2F.photos%2F%E9%9F%B3%E4%B9%90%20%2B%2050%25";
    const char *nested="%2F.photos%2F%E9%9F%B3%E4%B9%90%20%2B%2050%25%2F.nested";
    directory(album);
    directory(nested);
    const char *file="%2F.photos%2F%E9%9F%B3%E4%B9%90%20%2B%2050%25%2F.nested%2F%E8%BF%99%20%2B%20%25.zip";
    round_trip(file);
    assert(!access(TRANSFER_ROOT "/.photos/音乐 + 50%/.nested/这 + %.zip",F_OK));
    obj=listing(nested,0);
    assert(entry_named(obj,"这 + %.zip"));
    cJSON_Delete(obj);
    round_trip("%2F.hidden");
    round_trip("%2Fphoto%2Farchive.dat");
    round_trip("%2Fmusic%2F.keep");
    expect_list("/m/files?dir=photo",2,2,false); // original JPEG and new.jpg, no archive.dat
    expect_list("/m/files?dir=music",1,1,false);

    char encoded[320];
    snprintf(encoded,sizeof encoded,"%%2F%0255d",5);
    round_trip(encoded);
    snprintf(encoded,sizeof encoded,"%%2F%0256d",5);
    qg_transfer_upload(with_path("/m/put",encoded,2),NULL);expect_error(400);

    // Include each slash in the decoded byte count. The first directory is
    // deliberately missing, so the host's own PATH_MAX cannot mask validation.
    char long_path[1040];
    snprintf(long_path,sizeof long_path,"%%2F%0255d%%2F%0255d%%2F%0255d%%2F%0254d",1,2,3,4);
    qg_transfer_list(with_path("/m/files?offset=0",long_path,0));expect_error(404);
    strcat(long_path,"5");
    qg_transfer_list(with_path("/m/files?offset=0",long_path,0));expect_error(400);
    qg_transfer_mkdir(with_path("/m/mkdir",root,0));expect_error(400);
    qg_transfer_mkdir(with_path("/m/mkdir","%2Fbadbody",1));expect_error(400);
    qg_transfer_upload(with_path("/m/put",root,4),NULL);expect_error(400);

    directory("%2Fpages");
    for(int i=0;i<23;i++){
        snprintf(encoded,sizeof encoded,"%%2Fpages%%2Ffile-%02d",i);
        assert(qg_transfer_upload(with_path("/m/put",encoded,23),NULL)==ESP_OK && req.status==200);
    }
    for(int i=0;i<22;i++){
        snprintf(encoded,sizeof encoded,"%%2Fpages%%2Fz-dir-%02d",i);
        directory(encoded);
    }
    bool found[45]={0};
    for(int start_index=0;start_index<45;start_index+=20){
        obj=listing("%2Fpages",start_index);
        cJSON *files=cJSON_GetObjectItem(obj,"files");
        assert(cJSON_GetArraySize(files)==(start_index==40?5:20));
        assert(cJSON_IsTrue(cJSON_GetObjectItem(obj,"more"))==(start_index!=40));
        for(int i=0;i<cJSON_GetArraySize(files);i++){
            cJSON *e=cJSON_GetArrayItem(files,i);
            bool dir=cJSON_IsTrue(cJSON_GetObjectItem(e,"dir"));
            assert(dir==(start_index+i<22));
            int id=-1;
            assert(sscanf(cJSON_GetObjectItem(e,"name")->valuestring,dir?"z-dir-%d":"file-%d",&id)==1);
            assert(id>=0 && id<(dir?22:23));
            if(!dir)id+=22;
            assert(!found[id]);found[id]=true;
        }
        cJSON_Delete(obj);
    }
    for(int i=0;i<45;i++)assert(found[i]);

    // No query/header ambiguity, encoded traversal, malformed Unicode, or alias paths.
    qg_transfer_list(with_path("/m/files?dir=photo&offset=0",root,0));expect_error(400);
    qg_transfer_upload(with_path("/m/put?dir=music&name=a.mp3","%2Fmix",4),NULL);expect_error(400);
    static const char *bad[]={"relative","%2F.","%2F%2E%2E","%2Fphoto%2F.%2Fentry","%2Fphoto%2F..%2Fentry",
        "%2F..%2Fescape","%2F..%5Cescape","%2Fmusic%5C..%5Cescape","%2F%2Fescape",
        "%2Ffile%00.jpg","%2Fname%2","%2F%C0%AFescape","%2F%ED%A0%80","%2Fx%3Astream"};
    for(size_t i=0;i<sizeof bad/sizeof bad[0];i++){
        qg_transfer_upload(with_path("/m/put",bad[i],4),NULL);expect_error(400);assert(!reads);
        qg_transfer_mkdir(with_path("/m/mkdir",bad[i],0));expect_error(400);
        qg_transfer_download(with_path("/m/get",bad[i],0));expect_error(400);
        qg_transfer_list(with_path("/m/files?offset=0",bad[i],0));expect_error(400);
    }
    assert(access("escape",F_OK));
    assert(!mkdir("outside",0700));
    FILE *sentinel=fopen("outside/private","wb");
    assert(sentinel && fputs("preserve",sentinel)>=0 && !fclose(sentinel));
    assert(!symlink("../outside",TRANSFER_ROOT "/indirect"));
    assert(!symlink("../outside/private",TRANSFER_ROOT "/direct"));
    obj=listing(root,0);
    assert(!entry_named(obj,"indirect") && !entry_named(obj,"direct"));
    cJSON_Delete(obj);
    qg_transfer_list(with_path("/m/files?offset=0","%2Findirect",0));
    assert(req.status>=400);
    qg_transfer_download(with_path("/m/get","%2Fdirect",0));
    assert(req.status>=400 && !closed);
    qg_transfer_download(with_path("/m/get","%2Findirect%2Fprivate",0));
    assert(req.status>=400 && !closed);
    qg_transfer_upload(with_path("/m/put","%2Findirect%2Fnew",42),NULL);
    assert(req.status>=400 && access("outside/new",F_OK));
    qg_transfer_mkdir(with_path("/m/mkdir","%2Findirect%2Fother",0));
    assert(req.status>=400 && access("outside/other",F_OK));
    puts("PASS: root browsing, nested folders, file roundtrip, sorted pagination and path isolation");
}

int main(void)
{
    for(size_t i=0;i<sizeof sample;i++)sample[i]=(unsigned char)((i*29+7)%256);
    assert(mkdir(TRANSFER_ROOT,0700)==0);
    expect_list("/m/files?dir=inbox&offset=0",0,0,false);
    const char *put="/m/put?dir=inbox&name=%E9%9F%B3%E4%B9%90%20%2B%20a%26b%25.txt";
    const char *get="/m/get?name=%E9%9F%B3%E4%B9%90%20%2B%20a%26b%25.txt&dir=inbox";
    assert(qg_transfer_upload(start(put,sizeof sample),NULL)==ESP_OK && req.status==200);
    assert(offset==sizeof sample && !access("store/QGTransfer/音乐 + a&b%.txt",F_OK));
    expect_list("/m/files?dir=inbox",1,1,false);
    assert(strstr((const char*)response,"音乐 + a&b%.txt") && strstr((const char*)response,"32791"));
    qg_transfer_upload(start(put,4096),NULL);
    expect_error(409);
    assert(!reads);
    assert(qg_transfer_download(start(get,0))==ESP_OK && closed);
    assert(output==sizeof sample && !memcmp(sample,response,output));
    start(get,0);close_on_chunk=true;
    assert(qg_transfer_download(&req)==ESP_FAIL && !closed);
    qg_transfer_download(start("/m/get?dir=inbox&name=absent",0));
    expect_error(404);
    static const char *unsafe[]={"", ".", "..","..%2Fa", "%2Ehidden", "name%5Cfile", "a%00b",
        "%ff", "%c0%ae", "%F4%90%80%80", "%ED%A0%80", "%EF%80", "%", "%1",
        "a%0db", "a%7Cfile", "%20file", "a%20", "a.", "a:b", "a&dir=music", "a&name=b"};
    char url[500];
    for(size_t i=0;i<sizeof unsafe/sizeof unsafe[0];i++){
        snprintf(url,sizeof url,"/m/put?dir=inbox&name=%s",unsafe[i]);
        qg_transfer_upload(start(url,33),NULL);
        expect_error(400);
        qg_transfer_download(start(url,0));
        expect_error(400);
    }
    snprintf(url,sizeof url,"/m/get?dir=inbox&name=%0150d",1);
    qg_transfer_download(start(url,0));expect_error(404);
    snprintf(url,sizeof url,"/m/put?dir=inbox&name=%0151d",1);
    qg_transfer_upload(start(url,10),NULL);expect_error(400);
    qg_transfer_upload(start("/m/put?dir=QGData&name=sample",10),NULL);expect_error(400);
    qg_transfer_list(start("/m/files?dir=photo&offset=-1",0));expect_error(400);
    qg_transfer_upload(start("/m/put?dir=photo&name=image.png",10),NULL);expect_error(400);
    qg_transfer_upload(start("/m/put?dir=music&name=a.mp3.exe",10),NULL);expect_error(400);
    assert(qg_transfer_upload(start("/m/put?dir=music&name=a.Mp3",24),NULL)==ESP_OK);
    assert(qg_transfer_upload(start("/m/put?dir=photo&name=b.jPeG",13),NULL)==ESP_OK);
    expect_list("/m/files?dir=music",1,1,false);
    expect_list("/m/files?dir=photo",1,1,false);
    const char *cancel="/m/put?dir=inbox&name=unfinished";
    qg_transfer_upload(start(cancel,32u*1024*1024+1),NULL);expect_error(413);
    start(cancel,sizeof sample);stop_read=49;
    qg_transfer_upload(&req,NULL);expect_error(503);no_temps();
    start(cancel,sizeof sample);stall_read=55;
    qg_transfer_upload(&req,NULL);expect_error(503);no_temps();
    start(cancel,sizeof sample);break_read=72;
    qg_transfer_upload(&req,NULL);expect_error(503);no_temps();
    assert(access("store/QGTransfer/unfinished",F_OK));
    assert(!symlink("../photo/b.jPeG","store/QGTransfer/link"));
    qg_transfer_download(start("/m/get?dir=inbox&name=link",0));expect_error(404);
    assert(!mkdir("store/QGTransfer/nested",0700));
    assert(qg_transfer_upload(start("/m/put?dir=inbox&name=empty",0),NULL)==ESP_OK);
    assert(qg_transfer_download(start("/m/get?dir=inbox&name=empty",0))==ESP_OK && closed && !output);
    for(int i=0;i<24;i++){
        snprintf(url,sizeof url,"/m/put?dir=inbox&name=box-%02d",i);
        assert(qg_transfer_upload(start(url,17),NULL)==ESP_OK && req.status==200);
    }
    expect_list("/m/files?dir=inbox&offset=0",20,20,true);
    expect_list("/m/files?dir=inbox&offset=20",6,26,false);
    expect_list("/m/files?dir=inbox&offset=26",0,26,false);
    no_temps();
    puts("PASS: file roundtrip, UTF-8, pagination, media filters, collisions, traversal and cancellation");
    tree_tests();
    return 0;
}
