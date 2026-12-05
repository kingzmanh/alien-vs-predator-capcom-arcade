#ifndef LAN_H
#define LAN_H
#include "m68k.h"
typedef struct { char addr[32], name[32]; int port, total, joined, radmin; unsigned long seen; } lan_game;
int  lan_best_address(char *out, int n, int *is_radmin);   /* Radmin VPN address if there is one, else the LAN one */
void lan_announce(int port, int total, int joined);         /* host: call often while waiting for players */
void lan_announce_stop(void);
int  lan_listen(void);                                      /* joining side */
int  lan_poll(lan_game *out, int max);
void lan_listen_stop(void);
#endif
