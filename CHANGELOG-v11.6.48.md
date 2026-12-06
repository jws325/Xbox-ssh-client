# XSSH v11.6.48 — Synth audio and drum coexistence fix

Based directly on v11.6.47. The NV2A, wallpaper, margin, SSH and screensaver
code is unchanged.

- Process Ctrl+Space and numpad 0-9/+/- before the active synth captures keys,
  both for native USB HID and SDL keyboard event paths. Drum mode still needs
  to be enabled with Ctrl+Space; numpad 0 is inactive in that mode.
- Run synth buffer refills on a dedicated high-priority SDL thread, separate
  from display updates, SSH operations, and screen animation.
- Send note-on and note-off to that worker using atomic flags; oscillator
  phases/envelopes remain owned by one thread. Short taps are preserved.
- On exit, stop and join the worker before releasing DMA buffers and the audio
  hold. Initialization failure now releases resources before audio starts.
- Keep the original timbre, note layout, samples, volume controls and key
  shortcuts otherwise unchanged.

Host checks: `./tests/test-synth-regressions.sh`
GPU regression: `./tests/test-gpu-compositor.sh`
Full nxdk compilation and original Xbox playback are not available here.
