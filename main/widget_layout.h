#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Persisted IDs are append-only. Dimensions use cell counts, not pixels.
enum {
    WG_WEATHER, WG_DATE, WG_MAC, WG_FOCUS, WG_CODE, WG_PHOTO,
    WG_MUSIC, WG_SERVER, WG_CLIP, WG_VOLUME, WG_NOTICES, WG_BATTERY, WG_COUNT,
    WG_DECK, WG_IDLE
};
enum { WG_CAPACITY=8, WG_PAGES=3, WG_VERSION=1 };
typedef struct { uint8_t kind, size; } wg_tile_t;
typedef struct { uint8_t count; wg_tile_t tile[WG_CAPACITY]; } wg_layout_t;
typedef struct { uint8_t version; wg_layout_t page[WG_PAGES]; } wg_config_t;
static const wg_config_t wg_defaults={
    WG_VERSION, {
        {4,{{WG_WEATHER,4},{WG_DATE,2},{WG_MAC,1},{WG_FOCUS,1}}},
        {5,{{WG_CODE,2},{WG_MAC,2},{WG_SERVER,2},{WG_CLIP,1},{WG_BATTERY,1}}},
        {4,{{WG_PHOTO,4},{WG_MUSIC,2},{WG_VOLUME,1},{WG_NOTICES,1}}}
    }
};
_Static_assert(sizeof(wg_config_t)==52,"Unexpected layout padding");

// Try the first unoccupied cell in reading order. A later 2x2 may require
// moving one of the earlier small tiles. At most eight cells are examined.
static bool wg_place(const wg_layout_t *l,int cols,int i,unsigned used,uint8_t *pos)
{
    if(i==l->count)return true;
    int size=l->tile[i].size;
    unsigned bits=size==4?(3u|(3u<<cols)):size==2?3u:1u;
    for(int j=0;j<WG_CAPACITY;j++){
        if(size>1 && (j+1)%cols==0)continue;
        unsigned mask=bits<<j;
        if((mask&used)||mask>255u)continue;
        pos[i]=j;
        if(wg_place(l,cols,i+1,used|mask,pos))return true;
    }
    return false;
}
static bool wg_pack(const wg_layout_t *l,int cols,uint8_t *pos)
{
    if(l->count>WG_CAPACITY||(cols!=4&&cols!=2))return false;
    unsigned area=0;
    for(int i=0;i<l->count;i++){
        wg_tile_t t=l->tile[i];
        if(t.kind>=WG_COUNT||(t.size!=1&&t.size!=2&&t.size!=4))return false;
        area+=t.size;
    }
    return area<=WG_CAPACITY&&wg_place(l,cols,0,0,pos);
}
static bool wg_valid(const wg_layout_t *l)
{
    uint8_t pos[WG_CAPACITY];
    return wg_pack(l,4,pos)&&wg_pack(l,2,pos);
}
static bool wg_config_valid(const wg_config_t *cfg)
{
    if(cfg->version!=WG_VERSION)return false;
    for(int i=0;i<WG_PAGES;i++)if(!wg_valid(&cfg->page[i]))return false;
    return true;
}
static bool wg_resize(wg_layout_t *layout,int i,int size)
{
    if(i<0||i>=layout->count||size<1||size>4)return false;
    wg_layout_t copy=*layout;
    copy.tile[i].size=size;
    if(!wg_valid(&copy))return false;
    *layout=copy;
    return true;
}
static bool wg_swap(wg_layout_t *layout,int a,int b)
{
    if(a<0||a>=layout->count||b<0||b>=layout->count)return false;
    wg_tile_t tmp=layout->tile[a];
    layout->tile[a]=layout->tile[b];layout->tile[b]=tmp;
    return true;
}
static void wg_remove(wg_layout_t *layout,int i)
{
    if(i<0||i>=layout->count)return;
    memmove(&layout->tile[i],&layout->tile[i+1],(layout->count-i-1)*sizeof(wg_tile_t));
    layout->tile[--layout->count]=(wg_tile_t){0};
}
// A full page offers shrinking a tile explicitly. -1 means room already
// exists, -2 means all eight items are small and only replacement is possible.
static int wg_space(const wg_layout_t *layout,int preferred)
{
    int area=0,shrink=-2;
    for(int i=0;i<layout->count;i++){
        area+=layout->tile[i].size;
        if(layout->tile[i].size>1 && (shrink==-2||i==preferred))shrink=i;
    }
    return area<WG_CAPACITY?-1:shrink;
}
static bool wg_insert(wg_layout_t *layout,int kind,int shrink,int replace)
{
    if(kind<0||kind>=WG_COUNT||replace>=layout->count)return false;
    wg_layout_t copy=*layout;
    if(replace>=0)copy.tile[replace].kind=kind;
    else {
        if(copy.count>=WG_CAPACITY||shrink>=copy.count)return false;
        if(shrink>=0)copy.tile[shrink].size/=2;
        copy.tile[copy.count++]=(wg_tile_t){kind,1};
    }
    if(!wg_valid(&copy))return false;
    *layout=copy;
    return true;
}
