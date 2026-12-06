#ifndef XSSH_DRUMS_H
#define XSSH_DRUMS_H
#include <nxaudio.h>
#include <stdint.h>
#include <stdatomic.h>
#include <SDL.h>
typedef struct XsshDrumVoice {
    nxAudioVoice voice;
    struct XsshDrumVoice *next;
    uint32_t started_ms;
    int stopping;
} XsshDrumVoice;
typedef struct { nxAudioBuffer buffer; void *pcm; unsigned bytes; int created; } XsshDrumSample;
/* Single UI producer and a dedicated drum audio consumer. The ring has
   space for bursts of strikes without blocking keyboard/SSH event processing. */
#define XSSH_DRUM_QUEUE_CAPACITY 512u
typedef struct {
    XsshDrumSample sample[9];
    /* Only the audio worker reads or mutates the live voice list. */
    XsshDrumVoice *voices;
    SDL_Thread *worker;
    SDL_sem *wakeup;
    atomic_uint queue_write, queue_read;
    uint8_t pad_queue[XSSH_DRUM_QUEUE_CAPACITY];
    atomic_int worker_run, worker_done, requested_volume;
    int enabled, volume, loaded, audio_held;
} XsshDrums;
void xssh_drums_toggle(XsshDrums *d);
void xssh_drums_play(XsshDrums *d,int pad);
void xssh_drums_volume(XsshDrums *d,int direction);
void xssh_drums_pump(XsshDrums *d);
int xssh_drums_shutdown(XsshDrums *d);
#endif
