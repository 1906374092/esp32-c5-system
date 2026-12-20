#include "../main/widget_layout.h"
#include <assert.h>
#include <stdio.h>
static unsigned variants;
static void verify(wg_layout_t l,int remaining)
{
    assert(wg_valid(&l));
    ++variants;
    for(int cols=2;cols<=4;cols+=2){
        uint8_t pos[WG_CAPACITY];bool occupied[WG_CAPACITY]={0};
        assert(wg_pack(&l,cols,pos));
        for(int i=0;i<l.count;i++){
            int n=l.tile[i].size;
            for(int cell=0;cell<n;cell++){
                int at=pos[i]+cell%2+cell/2*cols;
                assert(at<WG_CAPACITY&&!occupied[at]&&at%cols>=pos[i]%cols);
                occupied[at]=true;
            }
        }
    }
    if(!remaining){
        int i=wg_space(&l,1);
        if(i==-2){assert(l.count==8);assert(wg_insert(&l,WG_PHOTO,-1,0));}
        else {assert(i>=0);assert(wg_insert(&l,WG_PHOTO,i,-1));}
        return;
    }
    for(int size=1;size<=remaining&&size<=4;size*=2){
        l.tile[l.count++]=(wg_tile_t){WG_FOCUS,size};
        verify(l,remaining-size);
        --l.count;
    }
}
int main(void)
{
    verify((wg_layout_t){0},8);
    wg_config_t c=wg_defaults;
    assert(wg_config_valid(&c));
    wg_layout_t *p=&c.page[0];
    assert(!wg_resize(p,2,2)&&!memcmp(&c,&wg_defaults,sizeof c));
    assert(!wg_resize(p,1,3));
    assert(wg_resize(p,0,2));
    assert(wg_space(p,1)==-1);
    assert(wg_insert(p,WG_CODE,-1,-1)&&p->count==5);
    assert(wg_swap(p,4,0)&&p->tile[0].kind==WG_CODE);
    assert(!wg_swap(p,0,5));
    wg_remove(p,0);
    assert(p->count==4&&p->tile[0].kind==WG_DATE);
    assert(!wg_insert(p,WG_COUNT,-1,-1));
    assert(!wg_insert(p,WG_CODE,5,-1));
    assert(wg_config_valid(&c));
    c.version=0;assert(!wg_config_valid(&c));
    c=wg_defaults;p->count=255;assert(!wg_config_valid(&c));
    c=wg_defaults;p->tile[1].size=3;assert(!wg_config_valid(&c));
    c=wg_defaults;p->tile[3].kind=255;assert(!wg_config_valid(&c));
    printf("M17: %u legal layouts, both orientations, persistent data and editing OK\n",variants);
}
