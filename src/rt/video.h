#ifndef VIDEO_H
#define VIDEO_H
#include "m68k.h"
int  video_init(const char *romdir);
void video_build_palette(void);
void video_vblank(void);            /* end of the visible frame */
void video_partial(int line);       /* draw lines not drawn yet, up to (not including) 'line' */
extern u16 cps2_output[6];
extern u16 cps2_objram[2][0x1000];
extern u32 cps2_objbank;
extern u16 cps_a[0x20], cps_b[0x20];
#endif
