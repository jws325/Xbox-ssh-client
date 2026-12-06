/* XSSH polyphonic keyboard synthesizer.
   Audio is mixed in software into a single low-latency 48 kHz stereo voice.
   Fixed two-slot DMA buffers are reused for the lifetime of synth mode;
   no allocations or audio-driver calls happen in the completion callback. */
#include "xssh_synth.h"
#include "xssh_audio.h"
#include <xboxkrnl/xboxkrnl.h>
#include <string.h>

#define SYNTH_BYTES (XSSH_SYNTH_FRAMES*4u)
#define SYNTH_SAMPLE_RATE 48000.0f
/* Standard synthesizer pitch-wheel range: +/- 2 semitones.
   Ratios are 2^(-2/12) and 2^(2/12). */
#define SYNTH_BEND_DOWN_RATIO 0.890898718f
#define SYNTH_BEND_UP_RATIO   1.122462048f
/* 20ms glide avoids zipper noise and returns smoothly to concert pitch. */
#define SYNTH_BEND_SLEW  (1.0f/960.0f)

/* Standalone Xbox-friendly sound patches. These are approximations, NOT
   verified copies of presets on wesellsaassynth.space: its settings were
   unavailable for inspection. No filter/resonance/reverb WebAudio emulation.
   No trig functions and no allocations in the audio mixing loop. */
typedef struct {
    const char *name;
    unsigned char shape;
    float attack, release, decay, filter, level;
} XsshSynthPreset;

enum { SHAPE_CLASSIC,SHAPE_PAD,SHAPE_LEAD,SHAPE_BASS,
       SHAPE_ORGAN,SHAPE_EKEYS,SHAPE_PLUCK,SHAPE_BELL };
static const XsshSynthPreset presets[XSSH_SYNTH_PRESET_COUNT]={
    /* name, shape, attack/sample, release/sample, decay/sample, LPF, level */
    {"Classic",       SHAPE_CLASSIC,1.0f/240.0f,  1.0f/4800.0f,1.0f,     1.0f, 1.00f},
    {"Warm Pad",      SHAPE_PAD,    1.0f/5760.0f, 1.0f/24000.0f,1.0f,   0.070f,0.95f},
    {"Analog Lead",   SHAPE_LEAD,   1.0f/144.0f,  1.0f/6240.0f,1.0f,    0.35f, 0.72f},
    {"Deep Bass",     SHAPE_BASS,   1.0f/192.0f,  1.0f/7680.0f,1.0f,    0.09f, 0.95f},
    {"Reed Organ",    SHAPE_ORGAN,  1.0f/360.0f,  1.0f/2400.0f,1.0f,    0.60f, 0.75f},
    {"Electric Keys", SHAPE_EKEYS, 1.0f/144.0f,  1.0f/9600.0f,0.99997f,0.48f, 0.90f},
    {"Bright Pluck",  SHAPE_PLUCK,  1.0f/96.0f,   1.0f/3360.0f,0.99986f,0.50f, 0.82f},
    {"Glass Bell",    SHAPE_BELL,   1.0f/144.0f,  1.0f/16000.0f,0.999965f,0.78f,0.60f}
};

int xssh_synth_preset(const XsshSynth *s){
    int n=atomic_load_explicit(&s->preset,memory_order_acquire);
    return (n>=0 && n<XSSH_SYNTH_PRESET_COUNT)?n:0;
}
const char *xssh_synth_preset_name(const XsshSynth *s){
    return presets[xssh_synth_preset(s)].name;
}
int xssh_synth_next_preset(XsshSynth *s){
    if(!atomic_load_explicit(&s->active,memory_order_acquire))
        return xssh_synth_preset(s);
    int prev=atomic_load_explicit(&s->preset,memory_order_relaxed);
    int next;
    do {
        next=(prev+1)%XSSH_SYNTH_PRESET_COUNT;
    } while(!atomic_compare_exchange_weak_explicit(&s->preset,&prev,next,
                                                   memory_order_release,memory_order_relaxed));
    return next;
}

static float triangle_at(float phase){
    float d=phase-0.5f;
    if(d<0.0f)d=-d;
    return 1.0f-4.0f*d;
}
static float wrap_phase(float p){return p-(float)(int)p;}
static float wave_at(unsigned shape,float phase){
    float t=triangle_at(phase), saw=2.0f*phase-1.0f;
    float square=phase<0.5f?1.0f:-1.0f;
    switch(shape){
    case SHAPE_PAD: return 0.94f*t+0.06f*saw;
    case SHAPE_LEAD:return 0.67f*saw+0.33f*square;
    case SHAPE_BASS:return 0.55f*square+0.45f*t;
    case SHAPE_ORGAN:return 0.52f*t+0.31f*triangle_at(wrap_phase(phase*2.0f))
                              +0.17f*triangle_at(wrap_phase(phase*3.0f));
    case SHAPE_EKEYS:return 0.76f*t+0.24f*triangle_at(wrap_phase(phase*2.0f));
    case SHAPE_PLUCK:return 0.70f*saw+0.30f*t;
    case SHAPE_BELL:return 0.62f*t+0.28f*triangle_at(wrap_phase(phase*2.0f))
                             +0.10f*triangle_at(wrap_phase(phase*4.0f));
    default:return 0.86f*t+0.14f*saw;
    }
}


static void buffer_complete(nxAudioVoice *voice,const nxAudioBuffer *buffer,void *context){
    XsshSynth *s=(XsshSynth*)context;
    (void)voice;
    if(buffer==&s->buffers[0])
        atomic_fetch_or_explicit(&s->completed,1u,memory_order_release);
    else if(buffer==&s->buffers[1])
        atomic_fetch_or_explicit(&s->completed,2u,memory_order_release);
}

void xssh_synth_init(XsshSynth *s){
    memset(s,0,sizeof(*s));
    atomic_init(&s->completed,0);
    atomic_init(&s->held_mask,0);
    atomic_init(&s->pending_on,0);
    atomic_init(&s->bend_keys,0);
    s->bend_ratio=1.0f;
    atomic_init(&s->active,0);
    atomic_init(&s->volume,50);
    atomic_init(&s->octave,4);
    atomic_init(&s->preset,0);
    s->audible_preset=0;
    s->pending_preset=0;
    atomic_init(&s->failed,0);
    atomic_init(&s->worker_run,0);
}

void xssh_synth_all_off(XsshSynth *s){
    atomic_store_explicit(&s->held_mask,0,memory_order_release);
    atomic_store_explicit(&s->pending_on,0,memory_order_release);
}

/* 0 = C, 1 = C#, etc. Equal temperament with A4=440 Hz.
   A constant table avoids libm powf() in the time-critical key path. */
static float note_hz(int octave,int semitone){
    static const float hz_c4[XSSH_SYNTH_NOTES]={
        261.62557f,277.18263f,293.66477f,311.12698f,329.62756f,
        349.22823f,369.99442f,391.99544f,415.30470f,440.00000f,
        466.16376f,493.88330f,523.25113f,554.36526f,587.32954f,
        622.25397f,659.25511f
    };
    float hz=hz_c4[semitone];
    while(octave>4){hz*=2.0f;octave--;}
    while(octave<4){hz*=0.5f;octave++;}
    return hz;
}

void xssh_synth_key(XsshSynth *s,int note,int down){
    if(!atomic_load_explicit(&s->active,memory_order_acquire) ||
       note<0 || note>=XSSH_SYNTH_NOTES)return;
    unsigned bit=1u<<(unsigned)note;
    if(down){
        /* Record even a very brief tap; release may arrive before next mix. */
        unsigned old=atomic_fetch_or_explicit(&s->held_mask,bit,memory_order_acq_rel);
        if(!(old&bit))atomic_fetch_or_explicit(&s->pending_on,bit,memory_order_release);
    }else{
        atomic_fetch_and_explicit(&s->held_mask,~bit,memory_order_release);
    }
}

void xssh_synth_octave(XsshSynth *s,int direction){
    int next=atomic_load_explicit(&s->octave,memory_order_relaxed)+direction;
    if(next<2)next=2;
    if(next>6)next=6;
    if(next!=atomic_load_explicit(&s->octave,memory_order_relaxed)){
        atomic_store_explicit(&s->octave,next,memory_order_release);
        xssh_synth_all_off(s);
    }
}
void xssh_synth_bend(XsshSynth *s,int side,int down){
    if(!atomic_load_explicit(&s->active,memory_order_acquire))return;
    unsigned bit=side<0?1u:2u;
    if(down)atomic_fetch_or_explicit(&s->bend_keys,bit,memory_order_release);
    else atomic_fetch_and_explicit(&s->bend_keys,~bit,memory_order_release);
}

void xssh_synth_volume(XsshSynth *s,int direction){
    int v=atomic_load_explicit(&s->volume,memory_order_relaxed)+direction*5;
    if(v<0)v=0;
    if(v>100)v=100;
    atomic_store_explicit(&s->volume,v,memory_order_release);
}

/* Consume all key transitions on the audio worker, without sharing any
   mutable oscillator/envelope state with the rendering and SSH thread. */
static void sync_notes(XsshSynth *s){
    unsigned pressed=atomic_exchange_explicit(&s->pending_on,0,memory_order_acq_rel);
    unsigned held=atomic_load_explicit(&s->held_mask,memory_order_acquire);
    int octave=atomic_load_explicit(&s->octave,memory_order_acquire);
    for(unsigned n=0;n<XSSH_SYNTH_NOTES;n++){
        unsigned bit=1u<<n;
        XsshSynthNote *v=&s->notes[n];
        if(pressed&bit){
            v->held=1;
            v->phase=0.0f;
            v->envelope=0.0f;
            v->tone_filter=0.0f;
            v->decay_amp=1.0f;
            v->increment=note_hz(octave,(int)n)/SYNTH_SAMPLE_RATE;
        }else{
            v->held=(held&bit)!=0;
        }
    }
}

/* All synthesis runs on the dedicated audio worker; the UI modifies only
   atomic preset index and held-key state. A small fade through zero avoids
   switching an active waveform abruptly at a non-zero sample amplitude. */
static void mix_pcm(XsshSynth *s,int16_t *dest){
    sync_notes(s);
    int requested=xssh_synth_preset(s);
    if(requested!=s->pending_preset){
        s->pending_preset=requested;
        s->preset_fade=256;
    }
    float volume=(float)atomic_load_explicit(&s->volume,memory_order_relaxed)/100.0f;
    for(unsigned frame=0;frame<XSSH_SYNTH_FRAMES;frame++){
        /* Switch waveform at the silent midpoint of the fade. Until then,
           render the old preset, avoiding a discontinuity at switch time. */
        if(s->preset_fade==128u){
            s->audible_preset=s->pending_preset;
            for(int n=0;n<XSSH_SYNTH_NOTES;n++){
                s->notes[n].tone_filter=0.0f;
                if(s->notes[n].held)s->notes[n].decay_amp=1.0f;
            }
        }
        const XsshSynthPreset *p=&presets[s->audible_preset];
        float gain=0.27f*p->level*volume;
        unsigned bend=atomic_load_explicit(&s->bend_keys,memory_order_relaxed)&3u;
        float target=bend==1u?SYNTH_BEND_DOWN_RATIO:
                     bend==2u?SYNTH_BEND_UP_RATIO:1.0f;
        s->bend_ratio+=(target-s->bend_ratio)*SYNTH_BEND_SLEW;
        float mix=0.0f;
        int sounding=0;
        for(int n=0;n<XSSH_SYNTH_NOTES;n++){
            XsshSynthNote *v=&s->notes[n];
            if(!v->held && v->envelope<=0.0001f){v->envelope=0.0f;continue;}
            if(v->held){
                v->envelope+=p->attack;
                if(v->envelope>1.0f)v->envelope=1.0f;
            }else{
                v->envelope-=p->release;
                if(v->envelope<0.0f)v->envelope=0.0f;
            }
            float wave=wave_at(p->shape,v->phase);
            /* One-pole lowpass provides a softer pad/bass timbre without
               expensive per-frame trigonometry or extra GPU/CPU threads. */
            v->tone_filter+=(wave-v->tone_filter)*p->filter;
            mix+=v->tone_filter*v->envelope*v->decay_amp;
            v->decay_amp*=p->decay;
            v->phase+=v->increment*s->bend_ratio;
            if(v->phase>=1.0f)v->phase-=1.0f;
            sounding++;
        }
        float amp=sounding?mix*gain:0.0f;
        if(s->preset_fade){
            unsigned remaining=s->preset_fade--;
            amp*=(remaining>128u?(float)(remaining-128u):(float)(128u-remaining)) /128.0f;
        }
        if(amp>0.95f)amp=0.95f;
        if(amp< -0.95f)amp=-0.95f;
        int16_t pcm=(int16_t)(amp*32767.0f);
        dest[frame*2]=pcm;
        dest[frame*2+1]=pcm;
    }
}

/* Continuous audio producer independent of SSH operations or GPU frames.
   Only the audio thread touches the streaming voice after initialization.
   A blocking 1080i frame can no longer starve the audio DMA queue. */
static int synth_worker(void *context){
    XsshSynth *s=(XsshSynth*)context;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    while(atomic_load_explicit(&s->worker_run,memory_order_acquire) &&
          !atomic_load_explicit(&s->failed,memory_order_acquire)){
        xssh_synth_pump(s);
        SDL_Delay(1);
    }
    return 0;
}

int xssh_synth_toggle(XsshSynth *s){
    if(atomic_load_explicit(&s->active,memory_order_acquire)){
        atomic_store_explicit(&s->active,0,memory_order_release);
        atomic_store_explicit(&s->bend_keys,0u,memory_order_release);
        xssh_synth_all_off(s);return 1;
    }
    if(s->failed)return 0;
    if(!s->initialized){
        /* The MP3 worker uses the same nxAudio engine. Hold prevents its
           xssh_audio_close() from shutting down this synth voice. */
        if(!xssh_audio_hold())return 0;
        s->audio_held=1;
        for(int i=0;i<2;i++){
            s->pcm[i]=MmAllocateContiguousMemoryEx(SYNTH_BYTES,0,0xFFFFFFFF,PAGE_SIZE,PAGE_READWRITE);
            if(!s->pcm[i] || !nxAudioBufferInitialize(&s->buffers[i],s->pcm[i],SYNTH_BYTES)){
                s->failed=1;
                (void)xssh_synth_shutdown(s);
                return 0;
            }
            memset(s->pcm[i],0,SYNTH_BYTES);
        }
        nxAudioFormat fmt={48000,2,2,NX_AUDIO_CODEC_PCM,NX_VOICE_TYPE_2D_STREAM};
        if(!nxAudioVoiceCreate(&s->voice,&fmt)){
            s->failed=1;(void)xssh_synth_shutdown(s);return 0;
        }
        s->voice_created=1;
        nxAudioBufferSetCallback(&s->voice,buffer_complete,s);
        if(!nxAudioVoiceSetMasterGain(&s->voice,1.0f)){
            s->failed=1;(void)xssh_synth_shutdown(s);return 0;
        }
        s->initialized=1;
    }
    atomic_store_explicit(&s->bend_keys,0u,memory_order_release);
    atomic_store_explicit(&s->active,1,memory_order_release);
    if(!s->worker){
        /* The producer primes both buffers before starting playback. Never
           start a voice if thread creation failed: release resources safely. */
        atomic_store_explicit(&s->worker_run,1,memory_order_release);
        s->worker=SDL_CreateThread(synth_worker,"xssh-synth-audio",s);
        if(!s->worker){
            atomic_store_explicit(&s->worker_run,0,memory_order_release);
            atomic_store_explicit(&s->active,0,memory_order_release);
            atomic_store_explicit(&s->failed,1,memory_order_release);
            (void)xssh_synth_shutdown(s);
            return 0;
        }
    }
    return 1;
}

void xssh_synth_pump(XsshSynth *s){
    if(!s->voice_created || s->stopping || s->failed)return;
    unsigned finished=atomic_exchange_explicit(&s->completed,0u,memory_order_acquire);
    s->busy_mask &= ~finished;
    for(unsigned i=0;i<2;i++){
        if(s->busy_mask & (1u<<i))continue;
        mix_pcm(s,(int16_t*)s->pcm[i]);
        if(!nxAudioBufferQueue(&s->voice,&s->buffers[i])){
            s->failed=1;return;
        }
        s->busy_mask |= 1u<<i;
    }
    if(!s->started && s->busy_mask){
        if(nxAudioVoiceStart(&s->voice))s->started=1;
        else s->failed=1;
    }
}

int xssh_synth_shutdown(XsshSynth *s){
    atomic_store_explicit(&s->active,0,memory_order_release);
    atomic_store_explicit(&s->bend_keys,0u,memory_order_release);
    atomic_store_explicit(&s->worker_run,0,memory_order_release);
    if(s->worker){
        SDL_WaitThread(s->worker,NULL);
        s->worker=NULL;
    }
    xssh_synth_all_off(s);
    if(s->voice_created){
        if(!s->stopping){
            nxAudioBufferSetCallback(&s->voice,NULL,NULL);
            nxAudioVoiceStop(&s->voice);
            s->stopping=1;
        }
        if(nxAudioVoiceGetState(&s->voice)!=NX_STOPPED)return 0;
        nxAudioVoiceDestroy(&s->voice);
        if(nxAudioFaulted())return 0;
        s->voice_created=0;
    }
    for(int i=0;i<2;i++){
        if(s->pcm[i])MmFreeContiguousMemory(s->pcm[i]);
        s->pcm[i]=NULL;
    }
    if(s->audio_held){xssh_audio_unhold();s->audio_held=0;}
    s->initialized=0;s->started=0;s->stopping=0;s->busy_mask=0;
    return 1;
}
