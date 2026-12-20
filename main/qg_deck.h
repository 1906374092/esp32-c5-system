#pragma once
#include "qg_link.h"
#include <string.h>

static const uint8_t qg_deck_defaults[3][8]={
    {QG_CMD_NOTES,QG_CMD_MAIL,QG_CMD_SHOW,QG_CMD_MEDIA,QG_CMD_SHOT,QG_CMD_BOARD,QG_CMD_FOCUS,QG_CMD_LOCK},
    {QG_CMD_PREV,QG_CMD_PLAY,QG_CMD_NEXT,QG_CMD_MUTE,QG_CMD_SHOT,QG_CMD_SHOW,QG_CMD_BOARD,QG_CMD_LOCK},
    {QG_CMD_JOIN,QG_CMD_MIC,QG_CMD_CAM,QG_CMD_SHARE,QG_CMD_NOTES,QG_CMD_DND,QG_CMD_MUTE,QG_CMD_LOCK}
};

static inline int qg_deck_step(int current,int step)
{
    int next=current+step;
    return next<QG_CMD_BUILD?QG_CMD_SLEEP:next>QG_CMD_SLEEP?QG_CMD_BUILD:next;
}

// Older companions can still stream a valid deck containing retired IDs.
// Preserve the other slots and fill gaps with unused actions from this profile.
static inline void qg_deck_migrate(unsigned profile,uint8_t deck[8])
{
    static const uint8_t legacy[8]={1,3,2,4,5,6,7,8};
    const uint8_t *defaults=qg_deck_defaults[profile];
    if(profile==0 && !memcmp(deck,legacy,sizeof legacy)){
        memcpy(deck,defaults,sizeof legacy);
        return;
    }
    uint32_t used=0;
    for(int i=0;i<8;i++)if(qg_shortcut(deck[i]))used|=1u<<deck[i];
    for(int i=0;i<8;i++){
        if(qg_shortcut(deck[i]))continue;
        for(int n=0;n<8;n++){
            uint8_t id=defaults[n];
            if(used&(1u<<id))continue;
            deck[i]=id;
            used|=1u<<id;
            break;
        }
    }
}
