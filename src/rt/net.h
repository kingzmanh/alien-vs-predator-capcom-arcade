/* Online play: every PC runs the same game; only the controls travel over the
   network.  One PC hosts, the others join it (LAN, Radmin VPN, or the internet
   with the port forwarded).  Each frame runs only once every player's controls
   for it have arrived, so all PCs stay identical. */
#ifndef NET_H
#define NET_H
#include "m68k.h"

/* per-player bits: 1 right, 2 left, 4 down, 8 up, 0x10/0x20/0x40 buttons, 0x100 start, 0x200 coin
   system bits (host only): 1 = operator test menu, 2 = service credit */
#define NET_PORT 7845
#define NET_MAXSLOT 3

typedef void (*net_idle_fn)(const char *status);   /* called while waiting: pump the window, show status */

int  net_host(int port, int total_players, int local_players, int delay, const u8 nv[128], net_idle_fn idle);
int  net_join(const char *host, int port, int local_players, u8 nv_out[128], net_idle_fn idle);
int  net_active(void);
int  net_first_slot(void);          /* first player slot this PC controls (0-based) */
int  net_local_count(void);
int  net_total(void);
/* hand in this PC's controls for the coming frame; returns 1 and fills slots[3] + *sys
   once frame 'frame' can run, 0 if still waiting for someone */
int  net_frame(u32 frame, const u32 *local_bits, u32 local_sys, u32 slots[NET_MAXSLOT], u32 *sys);
void net_poll(void);
void net_report_hash(u32 frame, u32 hash);          /* sync check every so often */
const char *net_status(void);                       /* short text for the title bar */
void net_close(void);
#endif
