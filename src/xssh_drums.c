/* Nonblocking drum-pad playback using separate nxAudio hardware voices.
   Files are 44.1 kHz mono WAV; SDL converts them once to 48 kHz stereo PCM. */
#include "xssh_drums.h"
#include "xssh_audio.h"
#include <SDL.h>
#include <xboxkrnl/xboxkrnl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifndef XSSH_DRUM_HOST_TEST
#include <windows.h>
#endif
#define DRUM_COUNT 9
static const char *files[DRUM_COUNT]={"1_kick.wav","2_snare.wav","3_hi_hat_closed.wav", "4_hi_hat_open.wav","5_tom_low.wav","6_tom_mid.wav","7_tom_high.wav","8_cymbal_crash.wav","9_cymbal_ride.wav"};
static int load_one(XsshDrumSample *s,int n){
    char path[120]; SDL_AudioSpec spec; Uint8 *raw=NULL; Uint32 length=0;
    snprintf(path,sizeof(path),"D:\\drums\\%s",files[n]);
    if(!SDL_LoadWAV(path,&spec,&raw,&length))return 0;
    SDL_AudioCVT cvt;
    if(SDL_BuildAudioCVT(&cvt,spec.format,spec.channels,spec.freq,AUDIO_S16SYS,2,48000)<0){SDL_FreeWAV(raw);return 0;}
    if(length>UINT32_MAX/(unsigned)cvt.len_mult){SDL_FreeWAV(raw);return 0;}
    cvt.len=(int)length;
    cvt.buf=(Uint8*)SDL_malloc((size_t)length*cvt.len_mult);
    if(!cvt.buf){SDL_FreeWAV(raw);return 0;}
    memcpy(cvt.buf,raw,length);SDL_FreeWAV(raw);
    if(SDL_ConvertAudio(&cvt)<0){SDL_free(cvt.buf);return 0;}
    unsigned bytes=(unsigned)cvt.len_cvt & ~3u;
    if(!bytes){SDL_free(cvt.buf);return 0;}
    s->pcm=MmAllocateContiguousMemoryEx(bytes,0,0xFFFFFFFF,PAGE_SIZE,PAGE_READWRITE);
    if(!s->pcm){SDL_free(cvt.buf);return 0;}
    memcpy(s->pcm,cvt.buf,bytes);SDL_free(cvt.buf);s->bytes=bytes;
    if(!nxAudioBufferInitialize(&s->buffer,s->pcm,bytes)){
        MmFreeContiguousMemory(s->pcm);s->pcm=NULL;s->bytes=0;
        return 0;
    }
    s->created=1;
    return 1;
}
/* All nxAudioVoice calls and the live list are owned by the drum worker.
   The UI thread only publishes keydowns and volume changes. */
static void drums_pump_voices(XsshDrums *d,int shutdown){
    uint32_t now=SDL_GetTicks();
    XsshDrumVoice **link=&d->voices;
    while(*link){
        XsshDrumVoice *v=*link;
        if(!v->stopping && (shutdown || (int32_t)(now-v->started_ms)>=0)){
            nxAudioVoiceStop(&v->voice);
            v->stopping=1;
        }
        if(v->stopping && nxAudioVoiceGetState(&v->voice)==NX_STOPPED){
            *link=v->next;
            nxAudioVoiceDestroy(&v->voice);
            free(v);
        }else link=&v->next;
    }
}

static void drums_start_voice(XsshDrums *d,int pad,int volume){
    if(pad<1||pad>DRUM_COUNT)return;
    XsshDrumSample *s=&d->sample[pad-1];
    if(!s->created)return;
    XsshDrumVoice *v=(XsshDrumVoice*)calloc(1,sizeof(*v));
    if(!v)return;
    nxAudioFormat fmt={48000,2,2,NX_AUDIO_CODEC_PCM,NX_VOICE_TYPE_2D_STREAM};
    if(!nxAudioVoiceCreate(&v->voice,&fmt)){free(v);return;}
    nxAudioVoiceSetMasterGain(&v->voice,(float)volume/100.0f);
    if(!nxAudioBufferQueue(&v->voice,&s->buffer) || !nxAudioVoiceStart(&v->voice)){
        nxAudioVoiceStop(&v->voice);
        /* Defer destruction until the APU reports NX_STOPPED. */
        v->stopping=1;
    }
    uint32_t duration_ms=(uint32_t)(((uint64_t)s->bytes*1000u+191999u)/192000u);
    v->started_ms=SDL_GetTicks()+duration_ms+20u;
    v->next=d->voices;
    d->voices=v;
}

static int drums_worker(void *ctx){
    XsshDrums *d=(XsshDrums*)ctx;
#ifndef XSSH_DRUM_HOST_TEST
    /* The nxdk SDL Windows backend maps:
       TIME_CRITICAL=15 (MP3), HIGH=+2 (synth), NORMAL=0 (main UI).
       Set this dedicated drum thread to +1 without changing other threads. */
    if(!SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL)){
        /* Native Xbox kernel fallback; the increment is process-relative. */
        KeSetBasePriorityThread(KeGetCurrentThread(),1);
    }
#endif
    int applied_volume=atomic_load_explicit(&d->requested_volume,memory_order_acquire);
    for(;;){
        int running=atomic_load_explicit(&d->worker_run,memory_order_acquire);
        if(running){
            int volume=atomic_load_explicit(&d->requested_volume,memory_order_acquire);
            if(volume!=applied_volume){
                for(XsshDrumVoice *v=d->voices;v;v=v->next)
                    if(!v->stopping)nxAudioVoiceSetMasterGain(&v->voice,(float)volume/100.0f);
                applied_volume=volume;
            }
            unsigned read=atomic_load_explicit(&d->queue_read,memory_order_relaxed);
            unsigned write=atomic_load_explicit(&d->queue_write,memory_order_acquire);
            while(read!=write){
                int pad=d->pad_queue[read & (XSSH_DRUM_QUEUE_CAPACITY-1u)];
                /* Release the slot before the next producer wrap. */
                atomic_store_explicit(&d->queue_read,++read,memory_order_release);
                drums_start_voice(d,pad,applied_volume);
                write=atomic_load_explicit(&d->queue_write,memory_order_acquire);
            }
        }
        drums_pump_voices(d,!running);
        if(!running && !d->voices)break;
        /* A keydown wakes this thread immediately; while voices are playing,
           poll their asynchronous stop state at 1 ms intervals. Idle drums
           cost no CPU time, leaving more time for MP3 and synth. */
        if(d->voices)SDL_SemWaitTimeout(d->wakeup,1);
        else SDL_SemWait(d->wakeup);
    }
    atomic_store_explicit(&d->worker_done,1,memory_order_release);
    return 0;
}

static void drums_release_samples(XsshDrums *d){
    for(int i=0;i<DRUM_COUNT;i++){
        if(d->sample[i].pcm){
            MmFreeContiguousMemory(d->sample[i].pcm);
            d->sample[i].pcm=NULL;
        }
        d->sample[i].bytes=0;
        d->sample[i].created=0;
    }
}

void xssh_drums_toggle(XsshDrums *d){
    if(d->enabled){d->enabled=0;return;}
    if(!d->loaded){
        /* An independent drum voice must keep the shared Xbox APU alive even
           when the higher-priority MP3 worker stops or changes tracks. */
        if(!xssh_audio_hold())return;
        d->audio_held=1;
        for(int i=0;i<DRUM_COUNT;i++)load_one(&d->sample[i],i);
        if(!d->volume)d->volume=70;
        atomic_init(&d->queue_read,0u);
        atomic_init(&d->queue_write,0u);
        atomic_init(&d->requested_volume,d->volume);
        atomic_init(&d->worker_done,0);
        atomic_init(&d->worker_run,1);
        d->wakeup=SDL_CreateSemaphore(0);
        if(!d->wakeup){
            drums_release_samples(d);
            xssh_audio_unhold();
            d->audio_held=0;
            return;
        }
        d->worker=SDL_CreateThread(drums_worker,"xssh-drums-audio",d);
        if(!d->worker){
            atomic_store(&d->worker_run,0);
            SDL_DestroySemaphore(d->wakeup);
            d->wakeup=NULL;
            drums_release_samples(d);
            xssh_audio_unhold();
            d->audio_held=0;
            return;
        }
        d->loaded=1;
    }
    d->enabled=1;
}

/* The audio worker now reaps completed samples independently of UI frames. */
void xssh_drums_pump(XsshDrums *d){(void)d;}

void xssh_drums_play(XsshDrums *d,int pad){
    if(!d->enabled||!d->worker||pad<1||pad>DRUM_COUNT)return;
    unsigned write=atomic_load_explicit(&d->queue_write,memory_order_relaxed);
    unsigned read=atomic_load_explicit(&d->queue_read,memory_order_acquire);
    if((unsigned)(write-read)>=XSSH_DRUM_QUEUE_CAPACITY)return;
    d->pad_queue[write & (XSSH_DRUM_QUEUE_CAPACITY-1u)]=(uint8_t)pad;
    atomic_store_explicit(&d->queue_write,write+1u,memory_order_release);
    SDL_SemPost(d->wakeup);
}

void xssh_drums_volume(XsshDrums *d,int direction){
    int volume=d->volume+direction*5;
    if(volume<0)volume=0;
    if(volume>100)volume=100;
    d->volume=volume;
    if(d->loaded)atomic_store_explicit(&d->requested_volume,volume,memory_order_release);
}

int xssh_drums_shutdown(XsshDrums *d){
    d->enabled=0;
    if(d->worker){
        atomic_store_explicit(&d->worker_run,0,memory_order_release);
        SDL_SemPost(d->wakeup);
        /* Do not free the voice list or DMA samples while the worker or APU
           may still reference them. The main loop retries this shutdown. */
        if(!atomic_load_explicit(&d->worker_done,memory_order_acquire))return 0;
        SDL_WaitThread(d->worker,NULL);
        d->worker=NULL;
        SDL_DestroySemaphore(d->wakeup);
        d->wakeup=NULL;
    }
    if(d->voices)return 0;
    drums_release_samples(d);
    if(d->audio_held){xssh_audio_unhold();d->audio_held=0;}
    memset(d,0,sizeof(*d));
    return 1;
}
