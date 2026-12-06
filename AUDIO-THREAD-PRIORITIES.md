# XSSH audio thread priorities (v11.6.49)

Priority hierarchy on original Xbox (nxdk SDL2 Windows backend):

1. MP3 decoding/streaming worker: `SDL_THREAD_PRIORITY_TIME_CRITICAL` (+15).
2. Synth mixing/refill worker: `SDL_THREAD_PRIORITY_HIGH` (+2).
3. Drum playback/voice-reaping worker: `THREAD_PRIORITY_ABOVE_NORMAL` (+1).
4. All existing non-audio threads retain their previous priority: UI/SSH/rendering normally run at NORMAL (0); MP3 diagnostic logger remains LOW.

Drum keydowns are posted by the main thread into a 512-entry single-producer/single-consumer ring. The drum worker owns all hardware voice operations and reclaims finished voices without a UI-loop dependency. The main thread only posts keydowns and atomic gain updates. The ring is bounded, so it cannot leak RAM; if it becomes full due to extreme input rates or a stalled worker, additional strikes cannot be queued until a slot becomes available.

The MP3 and synth priority requests are **unchanged** from v11.6.48. The new drum worker requests intermediate priority through native Win32/Xbox APIs, sleeps on an SDL semaphore when idle, and checks live voice completion every millisecond. The shared APU is held while the drum worker is active so stopping MP3 does not shut down drum audio. No other application thread is reprioritized.

Priority is a scheduling preference, not a hard deadline guarantee. Xbox hardware verification is still required.
