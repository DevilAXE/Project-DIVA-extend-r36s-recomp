/* Copiado de ProjectDivaRecomp (src/host/audio_out.h), MIT, (c) Rhalekey. Sin audio_out_waits. */
#ifndef DIVA_AUDIO_OUT_H
#define DIVA_AUDIO_OUT_H

#include <stdint.h>

void audio_out_start(void);

/* Queue PCM for one channel. Fits psp_audio_set_sink; volumes are 0x8000 at full. */
void audio_out_submit(int slot, const int16_t *samples, uint32_t frames, int stereo, uint32_t vl, uint32_t vr);

/* Buffers that ran short of data: audible as gaps, and a sign the game is behind. */
uint64_t audio_out_underruns(void);
/* How many times queued sound was thrown away because the game had got ahead of the card. */
uint64_t audio_out_trims(void);
/* In ms, how long the longest queue held at the last buffer made: the sound now waiting here. */
double audio_out_queued_now(void);
/* Each frame of a song, as only then is a long queue cut back. */
void audio_out_song_frame(void);

#endif
