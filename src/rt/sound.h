#ifndef SOUND_H
#define SOUND_H
#include "m68k.h"
int  sound_init(const char *romdir);
void sound_line(void);                      /* one scanline of the sound board */
void sound_set_sink(s16 *buf, int max);     /* where finished stereo samples go (24038 Hz) */
int  sound_sink_count(void);
#define SOUND_RATE 24038
#endif
