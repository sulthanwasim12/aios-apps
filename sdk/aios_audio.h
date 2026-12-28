/* AIOS audio for apps: wired headset playback (USB-C analog adapter) and
 * main-microphone capture on the WCD938x codec. The loudspeaker amplifiers
 * are not connected in AIOS. 48 kHz, 16-bit. */
#ifndef AIOS_AUDIO_H
#define AIOS_AUDIO_H
#include <stdint.h>
int  aios_play_open(void);			/* stereo 48 kHz; 0 = ok */
int  aios_play_write(const int16_t *frames, int nframes);
void aios_play_close(void);
void aios_set_volume(int pct);			/* 0..100 headset volume */
int  aios_rec_open(void);			/* mono 48 kHz; 0 = ok */
int  aios_rec_read(int16_t *frames, int nframes);
void aios_rec_close(void);
const char *aios_audio_error(void);
#endif
