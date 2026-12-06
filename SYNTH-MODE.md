# XSSH Synth Keyboard — v11.6.51

Toggle the live piano overlay with **Ctrl+Shift+S**. This works on the USB
HID Boot Keyboard and the SDL keyboard event path. The notes are local:
while the overlay is open, keyboard input is not forwarded to SSH.

## Keys

```text
Black:  W E   T Y U   O P
White: A S D F G H J K L ;
Notes: C D E F G A B C D E
```

The black notes, left to right, are C#, D#, F#, G#, A#, C#, D#.
White notes span C4 through E5 by default.

Hold keys to sustain notes; release to fade them out. Multiple keys
produce chords. Z/X shift octaves 2 through 6. -/+ adjust synth volume.
The keyboard visually highlights held notes.

**Reference site:** https://wesellsaassynth.space/

The website's dynamically generated keyboard mapping could not be read
reliably by the available tools. The mapping in this build is the standard
QWERTY piano mapping above; it is *not* a verified exact copy of the website.

## Audio notes

A dedicated nxAudio 48 kHz stereo voice mixes up to 17 held notes in C, using
a lightweight triangle/saw synthesizer and short attack/release. A dedicated high-priority audio thread keeps two fixed
512-frame physically contiguous buffers fed independently of the UI loop;
they are freed only after nxAudio confirms the voice has stopped. The audio
engine is held open while the synth voice exists so stopping the MP3 worker
does not shut it down.

Synth and drums can now be used together: enable drums with Ctrl+Space, then
play numpad 1-9 even while the piano is open. The synth audio worker runs
independently of the terminal render/SSH loop, reducing DMA underruns.

The synth audio path must be tested on actual Xbox hardware. Build and test
at 480p or 720p first; 1080i uses SDL software rendering per v11.6.46.

## v11.6.48 fixes

Synth mode no longer consumes numpad drum events. Toggle drums with Ctrl+Space
and use numpad 1-9 and +/- while the piano overlay is active. Numpad 0 remains
unused while drum mode is on. The synth's ordinary -/+ keys still adjust
synth volume. The dedicated audio worker keeps synth buffers filled during
GPU rendering or slow SSH operations, reducing crackle from audio underruns.

## v11.6.50 pitch bend

Hold `[` to bend every sounding synth note down two semitones, or `]` to bend
up two semitones. Releasing the bracket returns smoothly to normal pitch.
The bend applies to sustained notes and chords without retriggering them.
It uses a short 20 ms glide to avoid abrupt clicks, supports USB HID and SDL
keyboard press/release events, and is handled only by the high-priority synth
audio worker. If both brackets are held, bend returns to center.
Both controls are local to synth mode and do not go to the SSH session.
Drum numpad controls and MP3 / synth / drum thread priorities are unchanged.

## v11.6.51 synth sound patches

While the synth overlay is active, press **C** once to advance to the next
sound patch; after the last patch, it wraps to Classic. The currently selected
patch appears in the synth overlay and in the bottom status bar each time C is
pressed. Key repeat does not cycle patches. Existing notes and pitch bending
remain active. Press C has no special effect on ordinary SSH when synth mode is
closed. The USB HID and SDL keyboard paths are both supported.

Factory sounds, in order: **Classic**, **Warm Pad**, **Analog Lead**,
**Deep Bass**, **Reed Organ**, **Electric Keys**, **Bright Pluck**, **Glass Bell**.

Important: These are ORIGINAL APPROXIMATIONS of broadly familiar synthesis
sounds, not exact copies of the settings on https://wesellsaassynth.space/.
That website's preset names and detailed parameters were not accessible at
build time. No source preset was copied or verified. The eight approximations
use lightweight oscillator combinations, envelope timing and a one-pole filter
so they can run on the original Xbox without adding synth allocations, DMA
buffers, or audio threads. Classic remains the original v11.6.50 sound.

MP3/synth/drum thread priority settings remain as in v11.6.50. The synth worker
still owns all oscillator/filter mutable state, with the preset selected via
an atomic index. All other controls remain unchanged.
