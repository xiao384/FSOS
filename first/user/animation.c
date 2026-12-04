// Bounded nonblocking animation pool. Generation IDs prevent stale owners
// from cancelling or observing a newly reused slot.
#include "animation.h"
#include "idt.h"
typedef struct {int active;anim_id_t id;anim_type_t type;uint32_t start;int duration;} instance_t;
static instance_t pool[ANIM_POOL_SIZE];
static unsigned generation=1;static int enabled=1,finish_dirty=0;
static int g_reduced=0;  // Phase 9: reduced 模式
void anim_init(void){for(int i=0;i<ANIM_POOL_SIZE;i++)pool[i].active=0;enabled=1;finish_dirty=0;g_reduced=0;}
static instance_t* find(anim_id_t id){if(id<0)return 0;instance_t*p=&pool[(unsigned)id%ANIM_POOL_SIZE];return p->active&&p->id==id?p:0;}
anim_id_t anim_create(anim_type_t type,int duration){
    if(!enabled||type<0||type>=ANIM_TYPE_COUNT)return ANIM_INVALID;
    if(duration<ANIM_DURATION_MIN)duration=ANIM_DURATION_MIN;if(duration>ANIM_DURATION_MAX)duration=ANIM_DURATION_MAX;
    if(g_reduced)duration/=2;  // Phase 9: reduced 模式时长缩半
    if(duration<1)duration=1;
    for(int i=0;i<ANIM_POOL_SIZE;i++)if(!pool[i].active){
        if(++generation>=0x07ffffffu)generation=1;
        pool[i].id=(int)(generation*ANIM_POOL_SIZE+(unsigned)i);pool[i].type=type;pool[i].start=get_ticks();pool[i].duration=duration;pool[i].active=1;return pool[i].id;
    }
    return ANIM_INVALID;
}
void anim_cancel(anim_id_t id){instance_t*p=find(id);if(p){p->active=0;finish_dirty=1;}}
int anim_tick(void){
    uint32_t now=get_ticks();int dirty=finish_dirty;finish_dirty=0;
    for(int i=0;i<ANIM_POOL_SIZE;i++)if(pool[i].active){dirty=1;if(now-pool[i].start>=(uint32_t)pool[i].duration)pool[i].active=0;}
    return dirty; /* Include the final frame, so completed geometry is presented. */
}
int anim_is_active(anim_id_t id){return find(id)!=0;}
int anim_get_progress(anim_id_t id){instance_t*p=find(id);if(!p)return 1000;uint32_t elapsed=get_ticks()-p->start;if(elapsed>=(uint32_t)p->duration)return 1000;int t=(int)(elapsed*1000/(uint32_t)p->duration);return 1000-(1000-t)*(1000-t)/1000;}
void anim_set_enabled(int value){enabled=!!value;if(!enabled){for(int i=0;i<ANIM_POOL_SIZE;i++)if(pool[i].active){pool[i].active=0;finish_dirty=1;}}}
int anim_get_enabled(void){return enabled;}
void anim_set_reduced(int reduced){g_reduced=!!reduced;}
int anim_get_reduced(void){return g_reduced;}
int anim_structural_active(void){
    for(int i=0;i<ANIM_POOL_SIZE;i++)if(pool[i].active){
        switch(pool[i].type){
            case ANIM_WINDOW_OPEN: case ANIM_WINDOW_CLOSE:
            case ANIM_WINDOW_MINIMIZE: case ANIM_WINDOW_RESTORE:
            case ANIM_STARTMENU_OPEN: case ANIM_STARTMENU_CLOSE:
            case ANIM_SNAP_PREVIEW:
                return 1;
            default: break;
        }
    }
    return 0;
}
