/* Host test: fake hardware completes 512-frame buffers every ~10ms. The UI
   never pumps synthesis; a worker must replenish the stream during UI stalls. */
#include "xssh_synth.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t hw_lock=PTHREAD_MUTEX_INITIALIZER;
static atomic_int buffers_done;
static atomic_int allocations;
static atomic_int holds;
static atomic_int voice_count;
void *MmAllocateContiguousMemoryEx(size_t size,uintptr_t lo,uintptr_t hi,size_t align,unsigned prot){
    (void)lo;(void)hi;(void)align;(void)prot;
    void *p=calloc(1,size);if(p)atomic_fetch_add(&allocations,1);return p;
}
void MmFreeContiguousMemory(void *p){if(p){free(p);atomic_fetch_sub(&allocations,1);}}
int xssh_audio_hold(void){atomic_fetch_add(&holds,1);return 1;}
void xssh_audio_unhold(void){atomic_fetch_sub(&holds,1);}
bool nxAudioFaulted(void){return false;}
bool nxAudioBufferInitialize(nxAudioBuffer *b,const void *p,uint32_t bytes){b->buffer=p;b->size_bytes=bytes;return true;}
bool nxAudioVoiceCreate(nxAudioVoice *v,const nxAudioFormat *f){
    memset(v,0,sizeof(*v));v->state=NX_STOPPED;v->format=*f;atomic_fetch_add(&voice_count,1);return true;
}
void nxAudioBufferSetCallback(nxAudioVoice *v,nxAudioVoiceCallback cb,void *ctx){v->callback=cb;v->user_context=ctx;}
bool nxAudioBufferQueue(nxAudioVoice *v,const nxAudioBuffer *b){
    bool result=false;
    pthread_mutex_lock(&hw_lock);
    for(int i=0;i<2;i++)if(!v->buffers_hardware[i]){
        v->buffers_hardware[i]=b;result=true;break;
    }
    pthread_mutex_unlock(&hw_lock);
    return result;
}
bool nxAudioVoiceStart(nxAudioVoice *v){v->state=NX_PLAYING;return true;}
bool nxAudioVoiceStop(nxAudioVoice *v){v->state=NX_STOPPED;return true;}
nxAudioVoiceState nxAudioVoiceGetState(const nxAudioVoice *v){return v->state;}
void nxAudioVoiceDestroy(nxAudioVoice *v){(void)v;atomic_fetch_sub(&voice_count,1);}
bool nxAudioVoiceSetMasterGain(nxAudioVoice *v,float gain){v->master_gain=gain;return true;}
static int finish_next(XsshSynth *s){
    static int idx;
    const nxAudioBuffer *b=NULL;
    nxAudioVoice *v=&s->voice;
    pthread_mutex_lock(&hw_lock);
    if(v->buffers_hardware[idx]){
        b=v->buffers_hardware[idx];v->buffers_hardware[idx]=NULL;
    }else if(v->buffers_hardware[1-idx]){
        idx=1-idx;b=v->buffers_hardware[idx];v->buffers_hardware[idx]=NULL;
    }
    idx=1-idx;
    pthread_mutex_unlock(&hw_lock);
    if(b && v->callback){v->callback(v,b,v->user_context);atomic_fetch_add(&buffers_done,1);return 1;}
    return 0;
}
int main(void){
    XsshSynth synth;
    xssh_synth_init(&synth);
    assert(xssh_synth_toggle(&synth));
    assert(synth.worker);
    int missed=0;
    for(int tick=0;tick<80;tick++){
        if(tick%5==0){xssh_synth_key(&synth,tick%17,1);xssh_synth_key(&synth,tick%17,0);}
        /* Main thread doesn't call pump -- it emulates video/SSH blocking. */
        SDL_Delay(10);
        if(!finish_next(&synth))missed++;
    }
    assert(atomic_load(&buffers_done)>=70);
    assert(missed<=2);
    assert(xssh_synth_shutdown(&synth));
    assert(atomic_load(&holds)==0 && atomic_load(&allocations)==0);
    assert(atomic_load(&voice_count)==0);
    puts("PASS: synth worker replenishes audio during UI stalls, and shuts down without leaking");
    return 0;
}
