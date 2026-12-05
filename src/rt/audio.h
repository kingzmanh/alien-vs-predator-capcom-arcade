#ifndef AUDIO_H
#define AUDIO_H
#include <stdio.h>
#include "m68k.h"
int  audio_open(void);
void audio_open_test(void);
void audio_push(const s16 *in, int n);      /* n stereo samples at the chip's rate */
void audio_set_volume(int v);
void audio_capture(FILE *f);                /* test: raw 48 kHz stereo of what is queued for the device */
void audio_log(FILE *f);
#endif
