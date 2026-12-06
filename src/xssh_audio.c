#include "xssh_audio.h"
#include <SDL.h>
#include <nxaudio.h>
#include <stdatomic.h>
#include <string.h>

/* 512 ms per slot at 48 kHz / stereo / s16. Each is physically contiguous,
   so the driver's streaming descriptor list needs only one entry. */
#define SLOT_BYTES (96u * 1024u)
#define STOP_TIMEOUT_MS 500u
#define PROGRESS_TIMEOUT_MS 3000u

typedef struct {
    nxAudioBuffer buffer;
    uint8_t *data;
    uint64_t start;
    size_t length;
    int in_use;
} AudioSlot;

static atomic_uint audio_holds;
static SDL_SpinLock audio_lifecycle_lock;
/* The MP3 worker may run at realtime priority. Never busy-spin on a lock
   owned by the lower-priority UI thread: yield to avoid priority inversion. */
static void audio_lifecycle_acquire(void){
    while(!SDL_AtomicTryLock(&audio_lifecycle_lock))SDL_Delay(1);
}

static struct {
    nxAudioVoice voice;
    AudioSlot slots[2];
    atomic_uint completed;
    uint64_t submitted, played;
    int write_slot, started;
    Uint32 last_completion;
    int initialized, voice_created, volume;
} output;

static void completed_buffer(nxAudioVoice *voice, const nxAudioBuffer *buffer, void *context)
{
    (void)voice;
    (void)context;
    /* DISPATCH_LEVEL: no allocation, disk I/O, SDL calls or PCM copying. */
    if(buffer == &output.slots[0].buffer)
        atomic_fetch_or_explicit(&output.completed, 1u, memory_order_release);
    else if(buffer == &output.slots[1].buffer)
        atomic_fetch_or_explicit(&output.completed, 2u, memory_order_release);
}

int xssh_audio_faulted(void)
{
    return nxAudioFaulted();
}

int xssh_audio_open(void)
{
    /* Only one thread may initialize/shut down the shared Xbox APU. The
       MP3 decode worker runs independently of the main-thread synth. */
    audio_lifecycle_acquire();
    if(nxAudioFaulted()){
        SDL_AtomicUnlock(&audio_lifecycle_lock);
        return 0;
    }
    if(output.initialized){
        SDL_AtomicUnlock(&audio_lifecycle_lock);
        return 1;
    }
    nxAudioInitParams parameters = {0};
    if(!nxAudioInit(&parameters)){
        SDL_AtomicUnlock(&audio_lifecycle_lock);
        return 0;
    }
    output.initialized=1;
    for(unsigned i=0;i<2;i++){
        output.slots[i].data=MmAllocateContiguousMemoryEx(
            SLOT_BYTES,0,0xFFFFFFFF,PAGE_SIZE,PAGE_READWRITE);
        if(!output.slots[i].data){
            /* No voice has been created yet; rollback the partial init. */
            for(unsigned j=0;j<2;j++){
                if(output.slots[j].data)MmFreeContiguousMemory(output.slots[j].data);
                output.slots[j].data=NULL;
            }
            nxAudioShutdown();
            output.initialized=0;
            SDL_AtomicUnlock(&audio_lifecycle_lock);
            return 0;
        }
    }
    SDL_AtomicUnlock(&audio_lifecycle_lock);
    return 1;
}

int xssh_audio_acquire(uint8_t **data, size_t *capacity)
{
    if(!output.voice_created || nxAudioFaulted())return -1;
    if(output.write_slot<0){
        for(unsigned i=0;i<2;i++){
            if(!output.slots[i].in_use){output.write_slot=(int)i;break;}
        }
    }
    if(output.write_slot<0)return 0;
    *data=output.slots[output.write_slot].data;
    *capacity=SLOT_BYTES;
    return 1;
}

int xssh_audio_commit(size_t length)
{
    if(nxAudioFaulted() || output.write_slot<0 || !length ||
       length>SLOT_BYTES || (length&3))return 0;
    AudioSlot *slot=&output.slots[output.write_slot];
    slot->start=output.submitted;
    slot->length=length;
    if(!nxAudioBufferInitialize(&slot->buffer,slot->data,(uint32_t)length) ||
       !nxAudioBufferQueue(&output.voice,&slot->buffer) || nxAudioFaulted())
        return 0;
    if(output.submitted==output.played)output.last_completion=SDL_GetTicks();
    slot->in_use=1;
    output.submitted+=length;
    output.write_slot=-1;
    if(!output.started){
        if(!nxAudioVoiceStart(&output.voice) || nxAudioFaulted())return 0;
        output.started=1;
    }
    return 1;
}

int xssh_audio_stop(void)
{
    if(nxAudioFaulted())return 0;
    if(!output.voice_created)return 1;
    nxAudioBufferSetCallback(&output.voice,NULL,NULL);
    if(!nxAudioVoiceStop(&output.voice) || nxAudioFaulted())return 0;
    Uint32 start=SDL_GetTicks();
    while(nxAudioVoiceGetState(&output.voice)!=NX_STOPPED){
        if(nxAudioFaulted())return 0;
        if((Uint32)(SDL_GetTicks()-start)>=STOP_TIMEOUT_MS){
            nxAudioAbort();
            return 0;
        }
        SDL_Delay(1);
    }
    nxAudioVoiceDestroy(&output.voice);
    if(nxAudioFaulted())return 0;
    output.voice_created=0;
    atomic_store_explicit(&output.completed,0,memory_order_relaxed);
    for(unsigned i=0;i<2;i++)output.slots[i].in_use=0;
    output.write_slot=-1;
    output.started=0;
    return 1;
}

int xssh_audio_begin(int volume)
{
    if(!output.initialized || nxAudioFaulted())return 0;
    if(!xssh_audio_stop())return 0;
    output.submitted=output.played=0;
    output.write_slot=-1;
    output.started=0;
    output.volume=volume;
    output.last_completion=SDL_GetTicks();
    nxAudioFormat format={
        .sample_rate=48000, .channels=2, .bytes_per_sample=2,
        .codec=NX_AUDIO_CODEC_PCM, .type=NX_VOICE_TYPE_2D_STREAM
    };
    if(!nxAudioVoiceCreate(&output.voice,&format) || nxAudioFaulted())return 0;
    output.voice_created=1;
    nxAudioBufferSetCallback(&output.voice,completed_buffer,NULL);
    return nxAudioVoiceSetMasterGain(&output.voice,(float)volume/100.0f) &&
           !nxAudioFaulted();
}

int xssh_audio_poll(int volume, uint64_t *played, uint32_t *queued)
{
    if(nxAudioFaulted())return 0;
    unsigned completed=atomic_exchange_explicit(&output.completed,0,memory_order_acquire);
    for(unsigned i=0;i<2;i++){
        AudioSlot *slot=&output.slots[i];
        if((completed&(1u<<i)) && slot->in_use){
            uint64_t end=slot->start+slot->length;
            if(end>output.played)output.played=end;
            slot->in_use=0;
            output.last_completion=SDL_GetTicks();
        }
    }
    /* A paused/broken device must not look healthy merely because polling runs. */
    if(output.started && output.played<output.submitted &&
       (Uint32)(SDL_GetTicks()-output.last_completion)>PROGRESS_TIMEOUT_MS){
        nxAudioAbort();
        return 0;
    }
    if(output.voice_created && volume!=output.volume){
        if(!nxAudioVoiceSetMasterGain(&output.voice,(float)volume/100.0f) ||
           nxAudioFaulted())return 0;
        output.volume=volume;
    }
    *played=output.played;
    *queued=(uint32_t)(output.submitted-output.played);
    return 1;
}

int xssh_audio_hold(void)
{
    /* Pin the device BEFORE checking/init, so a concurrent MP3 close does
       not shut down the APU while the synth creates its own voice. */
    atomic_fetch_add_explicit(&audio_holds,1u,memory_order_acq_rel);
    if(!xssh_audio_open()){
        atomic_fetch_sub_explicit(&audio_holds,1u,memory_order_acq_rel);
        return 0;
    }
    return 1;
}

void xssh_audio_unhold(void)
{
    atomic_fetch_sub_explicit(&audio_holds,1u,memory_order_acq_rel);
}

int xssh_audio_close(void)
{
    audio_lifecycle_acquire();
    if(!xssh_audio_stop()){
        /* Hardware fault: DMA ownership may be uncertain. */
        nxAudioShutdown();
        SDL_AtomicUnlock(&audio_lifecycle_lock);
        return 0;
    }
    /* A different audio voice is still active (e.g. XSSH synth). Stop the
       MP3 voice but leave the entire APU and shared buffers allocated. */
    if(atomic_load_explicit(&audio_holds,memory_order_acquire)){
        SDL_AtomicUnlock(&audio_lifecycle_lock);
        return 1;
    }
    if(output.initialized){
        nxAudioShutdown();
        if(nxAudioFaulted()){
            SDL_AtomicUnlock(&audio_lifecycle_lock);
            return 0;
        }
        output.initialized=0;
    }
    for(unsigned i=0;i<2;i++){
        if(output.slots[i].data)MmFreeContiguousMemory(output.slots[i].data);
        output.slots[i].data=NULL;
    }
    SDL_AtomicUnlock(&audio_lifecycle_lock);
    return 1;
}
