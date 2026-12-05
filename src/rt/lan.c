/* Finding each other: this PC's addresses (Radmin VPN first), and hosts that
   announce their game once a second by broadcast on every network adapter,
   including the Radmin VPN one. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lan.h"

#define DISC_PORT 7846
#define AMAGIC 0x48505641u          /* "AVPH" */
typedef struct { u32 magic; u16 port; u8 total, joined; char name[32]; } Announce;

static int wsa_up;
static void wsa(void) { if (!wsa_up) { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); wsa_up = 1; } }

typedef struct { u32 ip, mask; int radmin; } Iface;
static int ifaces(Iface *out, int max)
{
    wsa();
    ULONG sz = 32768; IP_ADAPTER_ADDRESSES *aa = malloc(sz); int n = 0;
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, aa, &sz) == ERROR_BUFFER_OVERFLOW) {
        free(aa); aa = malloc(sz);
        if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, aa, &sz)) { free(aa); return 0; }
    }
    for (IP_ADAPTER_ADDRESSES *a = aa; a && n < max; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        char desc[256]; WideCharToMultiByte(CP_UTF8, 0, a->Description, -1, desc, sizeof desc, NULL, NULL);
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u && n < max; u = u->Next) {
            struct sockaddr_in *sa = (struct sockaddr_in *)u->Address.lpSockaddr;
            if (sa->sin_family != AF_INET) continue;
            u32 ip = ntohl(sa->sin_addr.s_addr);
            if ((ip >> 24) == 169 || (ip >> 24) == 127) continue;            /* no address / loopback */
            int pl = u->OnLinkPrefixLength;
            out[n].ip = ip; out[n].mask = pl ? 0xffffffffu << (32 - pl) : 0;
            out[n].radmin = strstr(desc, "Radmin") != NULL || (ip >> 24) == 26;
            n++;
        }
    }
    free(aa);
    return n;
}

static void ipstr(u32 ip, char *o, int n) { snprintf(o, n, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255); }

int lan_best_address(char *out, int n, int *is_radmin)
{
    Iface f[16]; int c = ifaces(f, 16), best = -1;
    for (int i = 0; i < c; i++) if (f[i].radmin) { best = i; break; }
    if (best < 0) for (int i = 0; i < c; i++) {
        u32 a = f[i].ip >> 24, b = (f[i].ip >> 16) & 255;
        if (a == 192 || a == 10 || (a == 172 && b >= 16 && b < 32)) { best = i; break; }
    }
    if (best < 0 && c) best = 0;
    if (best < 0) { snprintf(out, n, "127.0.0.1"); if (is_radmin) *is_radmin = 0; return 0; }
    ipstr(f[best].ip, out, n);
    if (is_radmin) *is_radmin = f[best].radmin;
    return 1;
}

/* ---- host side: announce ---- */
static SOCKET as = INVALID_SOCKET;
void lan_announce(int port, int total, int joined)
{
    wsa();
    if (as == INVALID_SOCKET) {
        as = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        BOOL on = TRUE; setsockopt(as, SOL_SOCKET, SO_BROADCAST, (char *)&on, sizeof on);
    }
    static DWORD last;
    if (GetTickCount() - last < 500) return;
    last = GetTickCount();
    Announce a = { AMAGIC, (u16)port, (u8)total, (u8)joined };
    DWORD nl = sizeof a.name; GetComputerNameA(a.name, &nl);
    struct sockaddr_in d = { 0 }; d.sin_family = AF_INET; d.sin_port = htons(DISC_PORT);
    d.sin_addr.s_addr = INADDR_BROADCAST;
    sendto(as, (char *)&a, sizeof a, 0, (struct sockaddr *)&d, sizeof d);
    Iface f[16]; int c = ifaces(f, 16);
    for (int i = 0; i < c; i++) {                           /* each network's own broadcast address, Radmin's included */
        d.sin_addr.s_addr = htonl(f[i].ip | ~f[i].mask);
        sendto(as, (char *)&a, sizeof a, 0, (struct sockaddr *)&d, sizeof d);
    }
    d.sin_addr.s_addr = htonl(0x7f000001);                  /* and this PC, for a second copy on the same machine */
    sendto(as, (char *)&a, sizeof a, 0, (struct sockaddr *)&d, sizeof d);
}
void lan_announce_stop(void) { if (as != INVALID_SOCKET) { closesocket(as); as = INVALID_SOCKET; } }

/* ---- joining side: listen ---- */
static SOCKET ls = INVALID_SOCKET;
static lan_game games[16]; static int ngames;
int lan_listen(void)
{
    wsa();
    if (ls != INVALID_SOCKET) return 0;
    ls = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    BOOL on = TRUE; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (char *)&on, sizeof on);
    u_long nb = 1; ioctlsocket(ls, FIONBIO, &nb);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons(DISC_PORT); a.sin_addr.s_addr = INADDR_ANY;
    if (bind(ls, (struct sockaddr *)&a, sizeof a)) { closesocket(ls); ls = INVALID_SOCKET; return -1; }
    ngames = 0;
    return 0;
}
int lan_poll(lan_game *out, int max)
{
    if (ls != INVALID_SOCKET) {
        char buf[256]; struct sockaddr_in from; int fl = sizeof from;
        for (;;) {
            int n = recvfrom(ls, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n < (int)sizeof(Announce)) break;
            Announce *a = (Announce *)buf;
            if (a->magic != AMAGIC) continue;
            char ip[32]; ipstr(ntohl(from.sin_addr.s_addr), ip, sizeof ip);
            int k = 0;
            for (; k < ngames; k++) if (!strcmp(games[k].addr, ip) && games[k].port == a->port) break;
            if (k == ngames) { if (ngames == 16) continue; ngames++; }
            snprintf(games[k].addr, sizeof games[k].addr, "%s", ip); games[k].port = a->port;
            a->name[31] = 0; snprintf(games[k].name, sizeof games[k].name, "%s", a->name);
            games[k].total = a->total; games[k].joined = a->joined; games[k].seen = GetTickCount();
            games[k].radmin = (ntohl(from.sin_addr.s_addr) >> 24) == 26;
        }
    }
    /* forget games not heard from for 4 seconds */
    for (int k = 0; k < ngames; k++) if (GetTickCount() - games[k].seen > 4000) { games[k] = games[--ngames]; k--; }
    int n = ngames < max ? ngames : max;
    memcpy(out, games, n * sizeof *out);
    /* Radmin VPN entries first, then home network, this PC's own loopback last */
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
        int ri = out[i].radmin ? 0 : !strncmp(out[i].addr, "127.", 4) ? 2 : 1, rj = out[j].radmin ? 0 : !strncmp(out[j].addr, "127.", 4) ? 2 : 1;
        if (rj < ri) { lan_game t = out[i]; out[i] = out[j]; out[j] = t; }
    }
    return n;
}
void lan_listen_stop(void) { if (ls != INVALID_SOCKET) { closesocket(ls); ls = INVALID_SOCKET; } }
