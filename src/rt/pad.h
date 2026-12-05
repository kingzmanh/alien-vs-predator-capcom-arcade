#ifndef PAD_H
#define PAD_H
#include "m68k.h"
/* bits: 1 right, 2 left, 4 down, 8 up, 0x10 attack, 0x20 jump, 0x40 shoot, 0x100 start, 0x200 coin */
void pad_start(void);
u32  pad_bits(int player);                  /* player 0-3, in connection order */
int  pad_name(int player, char *out, int n); /* 1 if a controller holds that player slot */
#endif
