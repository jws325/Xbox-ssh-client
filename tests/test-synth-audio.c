#include "xssh_synth.h"
#include "xssh_audio.h"
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int allocs,holds,voice_creates,voice_destroys;
void *MmAllocateContiguousMemoryEx(size_t size,uintptr_t lo,uintptr_t hi,size_t align,unsigned prot){
    (void)lo;(void)hi;(void)align;(void)prot;
    void *p=calloc(size,1);if(p)allocs++;return p;
}
void MmFreeContiguousMemory(void *p){if(p){allocs--;free(p);}}
int xssh_audio_hold(void){holds++;return 1;}
void xssh_audio_unhold(void){holds--;}
int xssh_audio_open(void){return 1;}
bool nxAudioFaulted(void){return 0;}
bool nxAudioBufferInitialize(nxAudioBuffer *b,const void *data,uint32_t len){b->buffer=data;b->size_bytes=len;return true;}
bool nxAudioVoiceCreate(nxAudioVoice *v,const nxAudioFormat *f){memset(v,0,sizeof(*v));v->state=NX_STOPPED;v->format=*f;voice_creates++;return true;}
void nxAudioBufferSetCallback(nxAudioVoice *v,nxAudioVoiceCallback cb,void *ctx){v->callback=cb;v->user_context=ctx;}
bool nxAudioBufferQueue(nxAudioVoice *v,const nxAudioBuffer *b){for(int i=0;i<2;i++)if(!v->buffers_hardware[i]){v->buffers_hardware[i]=b;return true;}return false;}
bool nxAudioVoiceStart(nxAudioVoice *v){v->state=NX_PLAYING;return true;}
bool nxAudioVoiceStop(nxAudioVoice *v){v->state=NX_STOPPED;return true;}
nxAudioVoiceState nxAudioVoiceGetState(const nxAudioVoice *v){return v->state;}
void nxAudioVoiceDestroy(nxAudioVoice *v){voice_destroys++;for(int i=0;i<2;i++)v->buffers_hardware[i]=NULL;}
bool nxAudioVoiceSetMasterGain(nxAudioVoice *v,float g){v->master_gain=g;return true;}
static void finish_one(XsshSynth *s,int i){
    nxAudioVoice *v=&s->voice;
    const nxAudioBuffer *b=v->buffers_hardware[i];
    assert(b);
    v->buffers_hardware[i]=NULL;
    if(v->callback)v->callback(v,b,v->user_context);
}
static int nonzero(const int16_t *data){for(unsigned i=0;i<XSSH_SYNTH_FRAMES*2;i++)if(data[i])return 1;return 0;}
int main(void){
    XsshSynth s;
    xssh_synth_init(&s);
    assert(s.volume==50 && s.octave==4 && !s.active);
    assert(XSSH_SYNTH_PRESET_COUNT==8 && xssh_synth_preset(&s)==0);
    assert(strcmp(xssh_synth_preset_name(&s),"Classic")==0);
    /* One press per patch and wrap; selected from keyboard/UI thread. */
    assert(xssh_synth_next_preset(&s)==0); /* inactive: no-op */
    assert(xssh_synth_toggle(&s));
    assert(allocs==2 && holds==1 && voice_creates==1);
    for(int i=1;i<XSSH_SYNTH_PRESET_COUNT;i++){
        assert(xssh_synth_next_preset(&s)==i);
        assert(xssh_synth_preset(&s)==i);
        assert(xssh_synth_preset_name(&s)[0]);
    }
    assert(xssh_synth_next_preset(&s)==0); /* wrap to unchanged sound */
    xssh_synth_pump(&s);
    assert(s.started && s.busy_mask==3 && !nonzero((const int16_t*)s.pcm[0]));
    /* Brief taps retain a pending attack even if keyup precedes the mix. */
    xssh_synth_key(&s,7,1);
    xssh_synth_key(&s,7,0);
    finish_one(&s,0);
    xssh_synth_pump(&s);
    assert(nonzero((const int16_t*)s.pcm[0]));
    assert(!atomic_load(&s.held_mask));
    xssh_synth_key(&s,0,1);
    xssh_synth_key(&s,4,1);
    finish_one(&s,1);
    xssh_synth_pump(&s);
    assert(nonzero((const int16_t*)s.pcm[1]));
    assert(s.notes[0].held && s.notes[4].held);
    xssh_synth_key(&s,0,0);
    xssh_synth_key(&s,4,0);
    for(int n=0;n<13;n++){
        finish_one(&s,(n+1)%2);
        xssh_synth_pump(&s);
    }
    assert(!s.notes[0].held && s.notes[0].envelope==0.0f);
    assert(!s.notes[4].held && s.notes[4].envelope==0.0f);
    /* Change presets while a note sustains: audio continues and the worker
       processes the new patch without DMA reallocations or voice changes. */
    xssh_synth_key(&s,0,1);
    for(int i=1;i<XSSH_SYNTH_PRESET_COUNT;i++){
        assert(xssh_synth_next_preset(&s)==i);
        finish_one(&s,i%2);xssh_synth_pump(&s);
        assert(nonzero((const int16_t*)s.pcm[i%2]));
        assert(allocs==2 && holds==1 && voice_creates==1);
    }
    xssh_synth_key(&s,0,0);
    assert(xssh_synth_next_preset(&s)==0);
    /* Test the oscillator's pitch-wheel multiplier while the DMA queue
       continues playing. Bends apply to the live stream, not note starts. */
    xssh_synth_bend(&s,1,1); /* hold ] */
    assert(atomic_load(&s.bend_keys)==2);
    for(int n=0;n<12;n++){finish_one(&s,n%2);xssh_synth_pump(&s);}
    assert(s.bend_ratio>1.10f && s.bend_ratio<1.13f);
    xssh_synth_bend(&s,-1,1); /* both => center */
    for(int n=0;n<12;n++){finish_one(&s,n%2);xssh_synth_pump(&s);}
    assert(s.bend_ratio>0.98f && s.bend_ratio<1.02f);
    xssh_synth_bend(&s,1,0); /* release ], keep [ */
    for(int n=0;n<12;n++){finish_one(&s,n%2);xssh_synth_pump(&s);}
    assert(s.bend_ratio>0.88f && s.bend_ratio<0.91f);
    xssh_synth_bend(&s,-1,0); /* back to center */
    for(int n=0;n<12;n++){finish_one(&s,n%2);xssh_synth_pump(&s);}
    assert(s.bend_ratio>0.98f && s.bend_ratio<1.02f);
    assert(xssh_synth_toggle(&s) && !s.active);
    assert(atomic_load(&s.bend_keys)==0);
    assert(xssh_synth_shutdown(&s));
    assert(allocs==0 && holds==0 && voice_creates==voice_destroys);
    puts("PASS: streaming synth, chords, note release, buffer reuse and cleanup");
    return 0;
}
