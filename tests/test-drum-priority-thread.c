/* Host test: rapid repeated drum strikes, intermediate worker priority,
   voice recycling, volume updates, and clean shutdown without DMA leaks. */
#include "xssh_drums.h"
#include <windows.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xboxkrnl/xboxkrnl.h>

static atomic_int voice_starts,voice_creates,voice_destroys,live_allocs,holds,priority_called,last_priority,gain_updates;
void *GetCurrentThread(void){return (void*)1;}
int SetThreadPriority(void *thread,int priority){
    (void)thread;
    atomic_store(&last_priority,priority);atomic_fetch_add(&priority_called,1);
    return 1;
}
void *KeGetCurrentThread(void){return (void*)1;}
long KeSetBasePriorityThread(void *thread,long value){(void)thread;(void)value;return 0;}
void *MmAllocateContiguousMemoryEx(size_t bytes,uintptr_t a,uintptr_t b,size_t align,unsigned prot){
    (void)a;(void)b;(void)align;(void)prot;void *p=calloc(1,bytes);
    if(p)atomic_fetch_add(&live_allocs,1);return p;
}
void MmFreeContiguousMemory(void *p){if(p){free(p);atomic_fetch_sub(&live_allocs,1);}}
int xssh_audio_hold(void){atomic_fetch_add(&holds,1);return 1;}
void xssh_audio_unhold(void){atomic_fetch_sub(&holds,1);}
bool nxAudioBufferInitialize(nxAudioBuffer *b,const void *data,uint32_t bytes){
    b->buffer=data;b->size_bytes=bytes;return true;
}
bool nxAudioVoiceCreate(nxAudioVoice *v,const nxAudioFormat *f){
    memset(v,0,sizeof(*v));v->state=NX_STOPPED;v->format=*f;
    atomic_fetch_add(&voice_creates,1);return true;
}
bool nxAudioBufferQueue(nxAudioVoice *v,const nxAudioBuffer *b){
    (void)v;(void)b;return true;
}
bool nxAudioVoiceStart(nxAudioVoice *v){v->state=NX_PLAYING;atomic_fetch_add(&voice_starts,1);return true;}
bool nxAudioVoiceStop(nxAudioVoice *v){v->state=NX_STOPPED;return true;}
nxAudioVoiceState nxAudioVoiceGetState(const nxAudioVoice *v){return v->state;}
void nxAudioVoiceDestroy(nxAudioVoice *v){(void)v;atomic_fetch_add(&voice_destroys,1);}
bool nxAudioVoiceSetMasterGain(nxAudioVoice *v,float gain){v->master_gain=gain;atomic_fetch_add(&gain_updates,1);return true;}

static void wait_for_count(atomic_int *value,int want){
    for(int i=0;i<1200 && atomic_load(value)<want;i++)SDL_Delay(1);
    assert(atomic_load(value)>=want);
}
int main(void){
    XsshDrums d={0};
    xssh_drums_toggle(&d);
    assert(d.enabled && d.worker && d.loaded);
    wait_for_count(&priority_called,1);
    assert(atomic_load(&last_priority)==THREAD_PRIORITY_ABOVE_NORMAL);

    enum { COUNT=180 };
    for(int i=0;i<COUNT;i++)xssh_drums_play(&d,1+i%9);
    wait_for_count(&voice_starts,COUNT);
    xssh_drums_volume(&d,-1);
    assert(d.volume==65);
    SDL_Delay(120);
    assert(atomic_load(&voice_destroys)==COUNT);
    assert(atomic_load(&gain_updates)>=COUNT);

    /* Turn mode off and back on; a single voice pool must survive both. */
    xssh_drums_toggle(&d);
    assert(!d.enabled);
    xssh_drums_play(&d,1);
    SDL_Delay(5);
    assert(atomic_load(&voice_starts)==COUNT);
    xssh_drums_toggle(&d);
    assert(d.enabled);
    for(int i=0;i<COUNT;i++)xssh_drums_play(&d,9);
    wait_for_count(&voice_starts,COUNT*2);

    int completed=0;
    for(int i=0;i<2000;i++){
        if(xssh_drums_shutdown(&d)){completed=1;break;}
        SDL_Delay(1);
    }
    assert(completed);
    assert(atomic_load(&holds)==0);
    assert(atomic_load(&live_allocs)==0);
    assert(atomic_load(&voice_creates)==atomic_load(&voice_destroys));
    assert(atomic_load(&voice_starts)==COUNT*2);
    printf("PASS: priority above normal; %d strikes in 2 bursts; voice cleanup; no allocations/holds leaked\n",COUNT*2);
    return 0;
}
