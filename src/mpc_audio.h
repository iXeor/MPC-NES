#ifndef MPC_AUDIO_H
#define MPC_AUDIO_H

#include <stdint.h>

int mpc_audio_init(void);
void mpc_audio_shutdown(void);

/* The PCM device's negotiated rate (44100 or 48000), or 0 when sound is not
   available.  The frontend configures QuickNES to generate this rate. */
int mpc_audio_rate(void);

/* Queue interleaved stereo signed 16-bit frames produced by the emulator. */
void mpc_audio_write(const int16_t *stereo, int frames);

/* Frames currently queued between the emulator and the ALSA thread. */
unsigned mpc_audio_buffered_frames(void);

/* Discard queued audio and make the thread wait for a fresh prefill before
   starting again (used when returning from a game to the ROM browser). */
void mpc_audio_flush(void);

#endif
