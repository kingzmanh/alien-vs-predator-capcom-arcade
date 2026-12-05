/* Online play over UDP.  Star layout: clients send their controls to the host,
   the host merges every player's controls per frame and sends the merged frames
   back.  Each packet repeats the last 32 frames, so a lost packet costs nothing.
   'delay' frames of input delay hide the network round trip. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <string.h>
#include "net.h"
#include "lan.h"

#define MAGIC 0x4e505641u               /* "AVPN" */
#define WIN 32
#define RING 256
enum { P_JOIN = 1, P_WELCOME, P_INPUT, P_MERGED, P_HASH, P_BYE };

typedef struct { u32 magic; u8 type, a, b, c; } Hdr;
typedef struct { Hdr h; u8 nv[128]; u8 first, count, total, delay; } Welcome;
typedef struct { Hdr h; u32 base; u8 n, first, count, pad; u16 bits[WIN][NET_MAXSLOT]; } Input;
typedef struct { Hdr h; u32 base; u8 n, pad[3]; u16 f[WIN][NET_MAXSLOT + 1]; } Merged;
typedef struct { Hdr h; u32 frame, hash; } Hash;

static SOCKET sk = INVALID_SOCKET;
static int is_host, active, first_slot, local_n, total, delay;
static struct { struct sockaddr_in addr; int used, first, count, welcomed; DWORD last_seen; } peer[NET_MAXSLOT];
static int npeer;
static struct sockaddr_in host_addr;
static u16 inbuf[RING][NET_MAXSLOT + 1];   /* merged controls per frame: slots + system */
static u8 have[RING];                        /* host: bit per slot received; client: 1 = merged frame known */
static u32 have_frame[RING];
static u32 sent_upto;                        /* highest frame whose local controls we have produced */
static u16 mine[RING][NET_MAXSLOT];          /* this PC's own controls, by frame */
static u32 mine_sys[RING];
static u32 merged_upto;                      /* host: frames < this are complete */
static u32 hashes[RING], hash_frame[RING];
static char status[160] = "";
static int desync;

static void sendto_addr(const void *p, int n, struct sockaddr_in *a) { sendto(sk, p, n, 0, (struct sockaddr *)a, sizeof *a); }

static int sock_open(int port)
{
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sk == INVALID_SOCKET) return -1;
    u_long nb = 1; ioctlsocket(sk, FIONBIO, &nb);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((u_short)port); a.sin_addr.s_addr = INADDR_ANY;
    if (bind(sk, (struct sockaddr *)&a, sizeof a)) return -1;
    return 0;
}

static int same_addr(struct sockaddr_in *a, struct sockaddr_in *b) { return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port; }

static void slot_set(u32 f, int slot, u16 bits, int sys_valid, u16 sys)
{
    u32 r = f % RING;
    if (have_frame[r] != f) { have_frame[r] = f; have[r] = 0; memset(inbuf[r], 0, sizeof inbuf[r]); }
    inbuf[r][slot] = bits; have[r] |= 1 << slot;
    if (sys_valid) inbuf[r][NET_MAXSLOT] = sys;
}

/* host: frames become complete when every slot has arrived (absent slots count as present) */
static void host_merge(void)
{
    u32 need = 0;
    for (int s = 0; s < NET_MAXSLOT; s++) need |= 1u << s;
    for (;;) {
        u32 f = merged_upto, r = f % RING;
        u32 got = have_frame[r] == f ? have[r] : 0;
        /* unused slots and slots of peers that left are always "here" */
        for (int s = 0; s < NET_MAXSLOT; s++) {
            int owned = s >= first_slot && s < first_slot + local_n;
            for (int p = 0; p < npeer; p++) if (peer[p].used && s >= peer[p].first && s < peer[p].first + peer[p].count) owned = 1;
            if (!owned) got |= 1u << s;
        }
        if ((got & need) != need || have_frame[r] != f) break;
        merged_upto++;
    }
}

static void host_send_merged(void)
{
    Merged m = { { MAGIC, P_MERGED } };
    u32 hi = merged_upto, lo = hi > WIN ? hi - WIN : 0;
    m.base = lo; m.n = (u8)(hi - lo);
    for (u32 f = lo; f < hi; f++) memcpy(m.f[f - lo], inbuf[f % RING], sizeof m.f[0]);
    for (int p = 0; p < npeer; p++) if (peer[p].used) sendto_addr(&m, sizeof m, &peer[p].addr);
}

static void client_send_input(void)
{
    Input in = { { MAGIC, P_INPUT } };
    u32 hi = sent_upto, lo = hi > WIN ? hi - WIN : 0;
    in.base = lo; in.n = (u8)(hi - lo); in.first = (u8)first_slot; in.count = (u8)local_n;
    for (u32 f = lo; f < hi; f++) memcpy(in.bits[f - lo], mine[f % RING], sizeof in.bits[0]);
    sendto_addr(&in, sizeof in, &host_addr);
}

void net_poll(void)
{
    if (sk == INVALID_SOCKET) return;
    char buf[2048]; struct sockaddr_in from; int fl = sizeof from;
    for (;;) {
        int n = recvfrom(sk, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n < (int)sizeof(Hdr)) break;
        Hdr *h = (Hdr *)buf;
        if (h->magic != MAGIC) continue;
        if (is_host) {
            int p = -1;
            for (int k = 0; k < npeer; k++) if (peer[k].used && same_addr(&peer[k].addr, &from)) p = k;
            if (p >= 0) peer[p].last_seen = GetTickCount();
            if (h->type == P_INPUT && p >= 0 && n >= (int)sizeof(Input)) {
                Input *in = (Input *)buf;
                peer[p].welcomed = 1;
                for (int k = 0; k < in->n; k++) {
                    u32 f = in->base + k;
                    if (f < merged_upto) continue;
                    for (int s = 0; s < peer[p].count; s++) slot_set(f, peer[p].first + s, in->bits[k][s], 0, 0);
                }
            } else if (h->type == P_HASH && n >= (int)sizeof(Hash)) {
                Hash *hh = (Hash *)buf; u32 r = hh->frame % RING;
                if (hash_frame[r] == hh->frame && hashes[r] != hh->hash) { desync = 1; fprintf(stderr, "sync check failed at frame %u: host %08x client %08x\n", hh->frame, hashes[r], hh->hash); }
            } else if (h->type == P_BYE && p >= 0) {
                peer[p].used = 0;                    /* their players just stand still from now on */
            }
        } else {
            if (h->type == P_MERGED && n >= (int)sizeof(Merged)) {
                Merged *m = (Merged *)buf;
                for (int k = 0; k < m->n; k++) {
                    u32 f = m->base + k, r = f % RING;
                    memcpy(inbuf[r], m->f[k], sizeof inbuf[r]); have[r] = 1; have_frame[r] = f;
                }
            }
        }
    }
    if (is_host) {
        DWORD now = GetTickCount();
        for (int k = 0; k < npeer; k++)
            if (peer[k].used && peer[k].welcomed && now - peer[k].last_seen > 10000) peer[k].used = 0;   /* gone for 10 s */
        host_merge();
    }
}

int net_host(int port, int total_players, int local_players, int dly, const u8 nv[128], net_idle_fn idle)
{
    if (sock_open(port)) return -1;
    memset(hash_frame, 0xff, sizeof hash_frame);
    is_host = 1; active = 1; delay = dly; first_slot = 0; local_n = local_players; total = local_players;
    char buf[512]; struct sockaddr_in from; int fl;
    while (total < total_players) {
        lan_announce(port, total_players, total);           /* lets joining PCs find this game */
        snprintf(status, sizeof status, "Hosting on port %d - waiting for players %d/%d", port, total, total_players);
        if (idle) idle(status);
        fl = sizeof from;
        int n = recvfrom(sk, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n >= (int)sizeof(Hdr) && ((Hdr *)buf)->magic == MAGIC && ((Hdr *)buf)->type == P_JOIN) {
            int dup = 0;
            for (int k = 0; k < npeer; k++) if (same_addr(&peer[k].addr, &from)) dup = 1;
            int want = ((Hdr *)buf)->a; if (want < 1) want = 1;
            if (!dup && total + want <= NET_MAXSLOT && npeer < NET_MAXSLOT) {
                peer[npeer].addr = from; peer[npeer].used = 1; peer[npeer].first = total; peer[npeer].count = want;
                peer[npeer].last_seen = GetTickCount(); npeer++; total += want;
            }
        }
        if (idle == NULL) Sleep(5);
    }
    lan_announce_stop();
    /* frames before the delay have no controls: everyone starts identical */
    for (u32 f = 0; f < (u32)delay; f++) for (int s = 0; s < NET_MAXSLOT; s++) slot_set(f, s, 0, 1, 0);
    host_merge();
    /* tell every client the line-up and the host's settings until they answer */
    DWORD t0 = GetTickCount();
    for (;;) {
        int all = 1;
        for (int k = 0; k < npeer; k++) if (peer[k].used && !peer[k].welcomed) {
            all = 0;
            Welcome w = { { MAGIC, P_WELCOME } }; memcpy(w.nv, nv, 128);
            w.first = (u8)peer[k].first; w.count = (u8)peer[k].count; w.total = (u8)total; w.delay = (u8)delay;
            sendto_addr(&w, sizeof w, &peer[k].addr);
        }
        if (all || GetTickCount() - t0 > 15000) break;
        snprintf(status, sizeof status, "Starting...");
        if (idle) idle(status);
        Sleep(20);
        net_poll();
    }
    sent_upto = delay;
    return 0;
}

int net_join(const char *host, int port, int local_players, u8 nv_out[128], net_idle_fn idle)
{
    if (sock_open(0)) return -1;
    is_host = 0; active = 1; local_n = local_players;
    struct addrinfo hints = { 0 }, *res = NULL; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    char ps[16]; snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) || !res) return -2;
    memcpy(&host_addr, res->ai_addr, sizeof host_addr); freeaddrinfo(res);
    char buf[2048]; struct sockaddr_in from; int fl;
    DWORD last = 0;
    for (;;) {
        if (GetTickCount() - last > 250) {
            Hdr j = { MAGIC, P_JOIN, (u8)local_players }; sendto_addr(&j, sizeof j, &host_addr); last = GetTickCount();
        }
        fl = sizeof from;
        int n = recvfrom(sk, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n >= (int)sizeof(Welcome) && ((Hdr *)buf)->magic == MAGIC && ((Hdr *)buf)->type == P_WELCOME) {
            Welcome *w = (Welcome *)buf;
            memcpy(nv_out, w->nv, 128); first_slot = w->first; local_n = w->count; total = w->total; delay = w->delay;
            break;
        }
        snprintf(status, sizeof status, "Joining %s:%d - waiting for the host to start", host, port);
        if (idle) idle(status); else Sleep(5);
    }
    for (u32 f = 0; f < (u32)delay; f++) { u32 r = f % RING; memset(inbuf[r], 0, sizeof inbuf[r]); have[r] = 1; have_frame[r] = f; memset(mine[r], 0, sizeof mine[r]); }
    sent_upto = delay;
    client_send_input();                         /* answers the welcome */
    return 0;
}

int net_frame(u32 frame, const u32 *local_bits, u32 local_sys, u32 slots[NET_MAXSLOT], u32 *sys)
{
    /* this PC's controls are used 'delay' frames from now */
    while (sent_upto <= frame + delay) {
        u32 f = sent_upto, r = f % RING;
        for (int s = 0; s < NET_MAXSLOT; s++) mine[r][s] = s < local_n ? (u16)local_bits[s] : 0;
        mine_sys[r] = local_sys;
        if (is_host) for (int s = 0; s < local_n; s++) slot_set(f, first_slot + s, mine[r][s], 1, (u16)local_sys);
        sent_upto++;
    }
    net_poll();
    if (is_host) { host_merge(); host_send_merged(); }
    else client_send_input();
    u32 r = frame % RING;
    int ready = is_host ? frame < merged_upto : (have_frame[r] == frame && have[r]);
    if (!ready) return 0;
    for (int s = 0; s < NET_MAXSLOT; s++) slots[s] = inbuf[r][s];
    *sys = inbuf[r][NET_MAXSLOT];
    return 1;
}

void net_report_hash(u32 frame, u32 hash)
{
    u32 r = frame % RING;
    hashes[r] = hash; hash_frame[r] = frame;
    if (!is_host) { Hash h = { { MAGIC, P_HASH }, frame, hash }; sendto_addr(&h, sizeof h, &host_addr); }
}

const char *net_status(void)
{
    if (!active) return "";
    int alive = 1;
    if (is_host) for (int k = 0; k < npeer; k++) if (peer[k].used) alive++;
    snprintf(status, sizeof status, "%s - %s, players %d-%d of %d%s", is_host ? "Hosting" : "Online",
             is_host ? (alive == npeer + 1 ? "everyone connected" : "a player left") : "connected",
             first_slot + 1, first_slot + local_n, total, desync ? " - OUT OF SYNC" : "");
    return status;
}

int net_active(void) { return active; }
int net_first_slot(void) { return first_slot; }
int net_local_count(void) { return local_n; }
int net_total(void) { return total; }
void net_close(void)
{
    if (sk == INVALID_SOCKET) return;
    if (!is_host) { Hdr b = { MAGIC, P_BYE }; for (int i = 0; i < 3; i++) sendto_addr(&b, sizeof b, &host_addr); }
    closesocket(sk); sk = INVALID_SOCKET; WSACleanup();
}
