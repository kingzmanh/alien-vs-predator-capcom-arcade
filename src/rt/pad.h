#ifndef PAD_H
#define PAD_H
#include "m68k.h"
/* bits: 1 right, 2 left, 4 down, 8 up, 0x10 attack, 0x20 jump, 0x40 shoot, 0x100 start, 0x200 coin */
#define PAD_SLOTS 8
void pad_start(void);
int  pad_take_changed(void);                 /* 1 once after a controller came or went */
u32  pad_bits(int slot);                    /* controller slot 0-7, in connection order */
int  pad_name(int slot, char *out, int n);  /* 1 if a controller is in that slot */
#endif
