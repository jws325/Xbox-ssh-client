#ifndef XSSH_SYNTH_H
#define XSSH_SYNTH_H
/* Small polyphonic software synth mixed into one nxAudio streaming voice.
   Keyboard notes are started on keydown and released on keyup. */
#include <nxaudio.h>
#include <stdatomic.h>
#include <SDL.h>
#include <stdint.h>

#define XSSH_SYNTH_NOTES 17
#define XSSH_SYNTH_FRAMES 512u
#define XSSH_SYNTH_PRESET_COUNT 8

typedef struct {
    float phase, increment, envelope;
    float tone_filter, decay_amp;
    unsigned char held;
} XsshSynthNote;

typedef struct {
    nxAudioVoice voice;
    nxAudioBuffer buffers[2];
    void *pcm[2];
    atomic_uint completed;
    /* UI posts held notes; audio worker owns phases and envelopes. */
    atomic_uint held_mask, pending_on;
    /* Physical [ and ] keys: bit 0 bends down, bit 1 bends up. */
    atomic_uint bend_keys;
    /* Only the audio worker touches this smoothed oscillator multiplier. */
    float bend_ratio;
    atomic_int active, volume, octave, preset, failed;
    /* Worker-owned state for a click-free sound-patch transition. */
    int audible_preset, pending_preset;
    unsigned preset_fade;
    atomic_int worker_run;
    SDL_Thread *worker;
    XsshSynthNote notes[XSSH_SYNTH_NOTES];
    unsigned busy_mask;
    int initialized, voice_created, started, stopping, audio_held;
} XsshSynth;

void xssh_synth_init(XsshSynth *s);
/* Returns 1 if mode was changed, 0 if audio startup failed. */
int xssh_synth_toggle(XsshSynth *s);
void xssh_synth_key(XsshSynth *s,int semitone,int down);
void xssh_synth_all_off(XsshSynth *s);
void xssh_synth_octave(XsshSynth *s,int direction);
void xssh_synth_volume(XsshSynth *s,int direction);
/* C cycles built-in sound patches; safe to invoke from the keyboard thread. */
int xssh_synth_next_preset(XsshSynth *s);
int xssh_synth_preset(const XsshSynth *s);
const char *xssh_synth_preset_name(const XsshSynth *s);
/* side: -1 for [, +1 for ]; down: 1=press, 0=release. */
void xssh_synth_bend(XsshSynth *s,int side,int down);
void xssh_synth_pump(XsshSynth *s);
/* Nonblocking; returns 0 while the APU has not yet stopped. */
int xssh_synth_shutdown(XsshSynth *s);
#endif
