/* Capcom CPS2 board, replaced by PC code. */
#ifndef CPS2_H
#define CPS2_H
#include "m68k.h"

#define SCR_W 384
#define SCR_H 224

extern u32 cps2_fb[SCR_W * SCR_H];      /* finished frame, 0x00RRGGBB */
extern u16 cps2_in[3];                  /* IN0, IN1, IN2 as the game reads them (active low) */
extern u32 cps2_frame_no;

int  cps2_init(const char *romdir);
void cps2_frame(void);                  /* runs one video frame */
void cps2_irq_ack(void);
void cps2_fatal(void);
void cps2_nvram_save(void);
void cps2_nvram_get(u8 out[128]);
void cps2_nvram_set(const u8 in[128]);

/* shared sound RAM (the game's side of the sound board) */
extern u8 cps2_qram[0x1000];
extern u8 cps2_z80_reset;               /* 1 = sound CPU held in reset */
#endif
