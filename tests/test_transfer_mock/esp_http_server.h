#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
typedef int esp_err_t;
enum { ESP_OK=0, ESP_FAIL=-1, ESP_ERR_NOT_FOUND=0x105, ESP_ERR_HTTPD_RESULT_TRUNC=0x7005,
       ESP_ERR_INVALID_ARG=0x102 };
typedef struct {
    const char *uri;
    const char *path_header;
    size_t content_len;
    int status;
} httpd_req_t;

static inline size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *key)
{
    return r && key && r->path_header && !strcasecmp(key,"X-QG-Path") ? strlen(r->path_header) : 0;
}
static inline esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r,const char *key,char *dst,size_t size)
{
    if(!r || !key || !dst || !size)return ESP_ERR_INVALID_ARG;
    if(!r->path_header || strcasecmp(key,"X-QG-Path"))return ESP_ERR_NOT_FOUND;
    size_t len=strlen(r->path_header);
    size_t copy=len<size?len:size-1;
    memcpy(dst,r->path_header,copy);
    dst[copy]='\0';
    return len<size?ESP_OK:ESP_ERR_HTTPD_RESULT_TRUNC;
}
