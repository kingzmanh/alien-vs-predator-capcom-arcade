/* Alien vs. Predator - PC native.  Window, input, audio, timing; or a hidden test run. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include "cps2.h"
#include "sound.h"
#include "audio.h"
#include "pad.h"
#include "controls.h"
#include "glpresent.h"
#include "net.h"
#include "mpmenu.h"
#include "lan.h"
#include "import.h"
#include <commdlg.h>
#include "../../res/resource.h"

static HWND hwnd;
static int running = 1, paused;
static const char *shotdir;

/* ---- settings (avsp.ini next to the exe, all optional) ---- */
static char cfg_last_host[64];
static int cfg_three = 1, cfg_net_delay = 3, cfg_scale = 3, cfg_fullscreen = 0, cfg_filter = 0, cfg_volume = 100, cfg_square = 0;
static void cfg_load(void)
{
    FILE *f = fopen("settings.ini", "r"); char ln[200], k[64]; int v;
    if (!f) return;
    while (fgets(ln, sizeof ln, f)) {
        char hv[64];
        if (sscanf(ln, " last_host = %63[^ ;\r\n]", hv) == 1) { snprintf(cfg_last_host, sizeof cfg_last_host, "%s", hv); continue; }
        { int pn; char pv[64]; if (sscanf(ln, " player%d = %63[^;\r\n]", &pn, pv) == 2 && pn >= 1 && pn <= 3) { ctl_from_text(pn - 1, pv); continue; } }
        if (sscanf(ln, " %63[a-z_] = %d", k, &v) == 2) {
            if (!strcmp(k, "scale")) cfg_scale = v;
            else if (!strcmp(k, "fullscreen")) cfg_fullscreen = v;
            else if (!strcmp(k, "filter")) cfg_filter = v;
            else if (!strcmp(k, "volume")) cfg_volume = v;
            else if (!strcmp(k, "net_delay")) cfg_net_delay = v;
            else if (!strcmp(k, "three_players")) cfg_three = v;
            else if (!strcmp(k, "square_pixels")) cfg_square = v;
        }
    }
    fclose(f);
    if (cfg_scale < 1) cfg_scale = 1;
    if (cfg_scale > 8) cfg_scale = 8;
}
static void cfg_save(void)
{
    FILE *f = fopen("settings.ini", "w");
    if (!f) return;
    fprintf(f, "; Alien vs. Predator - PC native\n"
               "scale = %d          ; window size, 1-8 (x 384x288)\n"
               "fullscreen = %d     ; F11 or Alt+Enter\n"
               "filter = %d         ; F5: 0 sharp, 1 smooth, 2 scanlines\n"
               "square_pixels = %d  ; 0 = 4:3 like the arcade monitor, 1 = 384x224 square pixels\n"
               "volume = %d       ; 0-100\n"
               "net_delay = %d     ; online play: frames of input delay (2 = same city, 3-4 = far away)\n"
               "three_players = %d ; 1 = up to 3 players, each with their own coin and start (the arcade default is 2)\n"
               "last_host = %s\n", cfg_scale, cfg_fullscreen, cfg_filter, cfg_square, cfg_volume, cfg_net_delay, cfg_three, cfg_last_host[0] ? cfg_last_host : "");
    for (int i = 0; i < 3; i++) { char t[32]; ctl_to_text(i, t, sizeof t); fprintf(f, "player%d = %s\n", i + 1, t); }
    fprintf(f, "; player lines: auto, keyboard, keyboard2, controller 1..8 (Controllers menu)\n");
    fclose(f);
}

static void save_bmp(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int w = SCR_W, h = SCR_H, row = w * 3, sz = 54 + row * h;
    u8 hd[54] = { 'B', 'M' };
    *(u32 *)(hd + 2) = sz; *(u32 *)(hd + 10) = 54; *(u32 *)(hd + 14) = 40;
    *(s32 *)(hd + 18) = w; *(s32 *)(hd + 22) = -h; *(u16 *)(hd + 26) = 1; *(u16 *)(hd + 28) = 24;
    *(u32 *)(hd + 34) = row * h;
    fwrite(hd, 1, 54, f);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) { u32 c = cps2_fb[y * w + x]; fputc(c & 255, f); fputc((c >> 8) & 255, f); fputc((c >> 16) & 255, f); }
    fclose(f);
}

void cps2_fatal(void)
{
    extern u32 m68k_trace_ring[64], m68k_trace_pos;
    fprintf(stderr, "frame %u, last blocks:", cps2_frame_no);
    for (int i = 0; i < 24; i++) fprintf(stderr, " %06x", m68k_trace_ring[(m68k_trace_pos - 24 + i) & 63]);
    fprintf(stderr, "\n");
    if (shotdir) { char p[600]; snprintf(p, sizeof p, "%s/fatal.bmp", shotdir); save_bmp(p); }
    if (hwnd) MessageBox(hwnd, "The game reached code that was not translated.\nThe address was added to misses.txt.", "Alien vs. Predator (Capcom arcade)", MB_OK | MB_ICONERROR);
}

/* ---- window ---- */
static HMENU menubar;
static int menu_cmd;
static WINDOWPLACEMENT wp_saved = { sizeof(WINDOWPLACEMENT) };
static void set_fullscreen(int on)
{
    DWORD st = GetWindowLong(hwnd, GWL_STYLE);
    if (on) {
        MONITORINFO mi = { sizeof mi };
        GetWindowPlacement(hwnd, &wp_saved);
        GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetMenu(hwnd, NULL);
        SetWindowLong(hwnd, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        ShowCursor(FALSE);
    } else {
        SetWindowLong(hwnd, GWL_STYLE, st | WS_OVERLAPPEDWINDOW);
        if (menubar) SetMenu(hwnd, menubar);
        SetWindowPlacement(hwnd, &wp_saved);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        ShowCursor(TRUE);
    }
    cfg_fullscreen = on;
}

static u32 *scaled; static int scaled_n;
static void present(void)
{
    RECT r; GetClientRect(hwnd, &r);
    int cw = r.right, ch = r.bottom;
    if (cw <= 0 || ch <= 0) return;
    int aw = cfg_square ? SCR_W : 4, ah = cfg_square ? SCR_H : 3;
    int w = cw, h = cw * ah / aw;
    if (h > ch) { h = ch; w = ch * aw / ah; }
    int ox = (cw - w) / 2, oy = (ch - h) / 2;
    if (gl_ok()) { gl_present(cps2_fb, SCR_W, SCR_H, cw, ch, ox, oy, w, h, cfg_filter); return; }
    HDC dc = GetDC(hwnd);
    const u32 *src = cps2_fb; int sw = SCR_W, sh = SCR_H;
    if (cfg_filter != 1) {
        /* whole-number enlargement first keeps the pixels crisp; the last stretch is then small */
        int n = (h + SCR_H - 1) / SCR_H;
        if (n < 1) n = 1;
        if (n > 6) n = 6;
        if (n != scaled_n) { free(scaled); scaled = malloc((size_t)SCR_W * n * SCR_H * n * 4); scaled_n = n; }
        for (int y = 0; y < SCR_H; y++) {
            u32 *d = scaled + (size_t)y * n * SCR_W * n;
            const u32 *s = cps2_fb + y * SCR_W;
            for (int x = 0; x < SCR_W; x++) for (int k = 0; k < n; k++) *d++ = s[x];
            for (int k = 1; k < n; k++) {
                u32 *d2 = scaled + ((size_t)y * n + k) * SCR_W * n;
                if (cfg_filter == 2 && k == n - 1 && n > 1) {
                    const u32 *s2 = scaled + (size_t)y * n * SCR_W * n;
                    for (int x = 0; x < SCR_W * n; x++) d2[x] = (s2[x] >> 1) & 0x7f7f7f;
                } else
                    memcpy(d2, scaled + (size_t)y * n * SCR_W * n, (size_t)SCR_W * n * 4);
            }
        }
        src = scaled; sw = SCR_W * n; sh = SCR_H * n;
    }
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), sw, -sh, 1, 32, BI_RGB } };
    SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, NULL);
    StretchDIBits(dc, ox, oy, w, h, 0, 0, sw, sh, src, &bi, DIB_RGB_COLORS, SRCCOPY);
    if (ox > 0) { RECT a = { 0, 0, ox, ch }, b = { ox + w, 0, cw, ch }; FillRect(dc, &a, GetStockObject(BLACK_BRUSH)); FillRect(dc, &b, GetStockObject(BLACK_BRUSH)); }
    if (oy > 0) { RECT a = { 0, 0, cw, oy }, b = { 0, oy + h, cw, ch }; FillRect(dc, &a, GetStockObject(BLACK_BRUSH)); FillRect(dc, &b, GetStockObject(BLACK_BRUSH)); }
    ReleaseDC(hwnd, dc);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE: running = 0; return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_COMMAND:
        if (LOWORD(wp) == IDM_HOST || LOWORD(wp) == IDM_JOIN || LOWORD(wp) == IDM_LEAVE) { menu_cmd = LOWORD(wp); return 0; }
        if (LOWORD(wp) >= IDM_CTRL && LOWORD(wp) < IDM_CTRL + 96) {
            int pl = (LOWORD(wp) - IDM_CTRL) / 32, c = (LOWORD(wp) - IDM_CTRL) % 32;
            ctl_choose(pl, c == 0 ? CTL_AUTO : c == 1 ? CTL_KB1 : c == 2 ? CTL_KB2 : CTL_PAD, c - 3);
            mp_refresh_controllers(h); cfg_save();
            return 0;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_KEYMENU && lp == 0) return 0;
        break;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN && !(lp & 0x40000000)) { set_fullscreen(!cfg_fullscreen); return 0; }
        break;
    case WM_KEYDOWN:
        if (lp & 0x40000000) return 0;
        if (wp == VK_ESCAPE) running = 0;
        else if (wp == VK_F11) set_fullscreen(!cfg_fullscreen);
        else if (wp == VK_F5) cfg_filter = (cfg_filter + 1) % 3;
        else if (wp == VK_F6) cfg_square = !cfg_square;
        else if (wp == 'P') paused = !paused;
        else if (wp == VK_F12) { CreateDirectory("screenshots", NULL); char p[100]; snprintf(p, sizeof p, "screenshots/avsp_%u.bmp", cps2_frame_no); save_bmp(p); }
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- input: keyboard for player 1 and 2, any XInput pads for players 1-3 ---- */
static int key(int vk) { return GetForegroundWindow() == hwnd && (GetAsyncKeyState(vk) & 0x8000); }

/* this PC's controls, per local player: 1 right, 2 left, 4 down, 8 up, 0x10 attack, 0x20 jump,
   0x40 shoot, 0x100 start, 0x200 coin.  Local player 1 = arrows + Z X C + 1/5 + first pad,
   local player 2 = T F G H + A S D + 2/6 + second pad, local player 3 = third pad + 3/7.
   sys: 1 operator test menu (F2), 2 service credit (9) */
static u32 keyboard_set(int set)
{
    u32 b = 0;
    if (set == 1) {
        if (key(VK_RIGHT)) b |= 1;
        if (key(VK_LEFT)) b |= 2;
        if (key(VK_DOWN)) b |= 4;
        if (key(VK_UP)) b |= 8;
        if (key('Z') || key(VK_LCONTROL)) b |= 0x10;
        if (key('X') || key(VK_LMENU)) b |= 0x20;
        if (key('C') || key(VK_SPACE)) b |= 0x40;
    } else if (set == 2) {
        if (key('H')) b |= 1;
        if (key('F')) b |= 2;
        if (key('G')) b |= 4;
        if (key('T')) b |= 8;
        if (key('A')) b |= 0x10;
        if (key('S')) b |= 0x20;
        if (key('D')) b |= 0x40;
    }
    return b;
}

/* this PC's controls, per local player, from the Controllers menu choices:
   1 right, 2 left, 4 down, 8 up, 0x10 attack, 0x20 jump, 0x40 shoot, 0x100 start, 0x200 coin.
   sys: 1 operator test menu (F2), 2 service credit (9) */
static void local_input(u32 p[3], u32 *sys)
{
    int kb[CTL_PLAYERS], pd[CTL_PLAYERS];
    ctl_resolve_all(kb, pd);
    *sys = 0;
    for (int i = 0; i < 3; i++) {
        p[i] = keyboard_set(kb[i]);
        if (pd[i] >= 0) p[i] |= pad_bits(pd[i]);
        if (key('1' + i)) p[i] |= 0x100;
        if (key('5' + i)) p[i] |= 0x200;
    }
    if (key(VK_F2)) *sys |= 1;
    if (key('9')) *sys |= 2;
}

/* board inputs from the three player slots */
static void compose_input(const u32 slot[3], u32 sys)
{
    u16 in2 = 0xffff;
    for (int i = 0; i < 3; i++) {
        if (slot[i] & 0x100) in2 &= ~(0x100 << i);
        if (slot[i] & 0x200) in2 &= ~(0x1000 << i);
    }
    if (sys & 1) in2 &= ~0x0002;
    if (sys & 2) in2 &= ~0x0004;
    cps2_in[0] = ~((slot[0] & 0x7f) | ((slot[1] & 0x7f) << 8)); cps2_in[1] = ~(slot[2] & 0x7f); cps2_in[2] = in2;
}

static void read_input(void)
{
    u32 p[3], sys; local_input(p, &sys); compose_input(p, sys);
}

#define AFRAMES 512
static s16 mixbuf[AFRAMES * 2];
static double perf_sum, perf_max; static int perf_n, late_frames, skipped, skipped_total, net_waits;
static FILE *hashlog;

/* scripted input for hidden test runs: "frame:port:mask[:hold]" presses (active for 'hold' frames) */
static struct { u32 frame, port, mask, hold; } script[200000];
static int nscript;
static void script_local(u32 f, u32 p[3])
{
    for (int k = 0; k < nscript; k++) {
        if (f < script[k].frame || f >= script[k].frame + script[k].hold) continue;
        u32 m = script[k].mask;
        if (script[k].port == 0) { p[0] |= m & 0x7f; p[1] |= (m >> 8) & 0x7f; }
        else if (script[k].port == 1) p[2] |= m & 0x7f;
        else for (int i = 0; i < 3; i++) { if (m & (0x100 << i)) p[i] |= 0x100; if (m & (0x1000 << i)) p[i] |= 0x200; }
    }
}
static u32 state_hash(void)
{
    u32 h = 2166136261u;
    for (int i = 0; i < 0x10000; i++) h = (h ^ m68k_mem[0xff0000 + i]) * 16777619u;
    for (int i = 0; i < 0x1000; i++) h = (h ^ cps2_qram[i]) * 16777619u;
    return h;
}

static const char *irqlog;
/* test: RAM dumps and pokes at given frames */
static struct { u32 frame; u32 addr; u32 val; int size; char path[260]; } act[64]; static int nact;
static void do_actions(u32 f)
{
    for (int k = 0; k < nact; k++) if (act[k].frame == f) {
        if (act[k].path[0]) { FILE *o = fopen(act[k].path, "wb"); if (o) { fwrite(m68k_mem + 0xff0000, 1, 0x10000, o); fclose(o); } }
        else if (act[k].size == 1) w8(act[k].addr, act[k].val); else w16(act[k].addr, act[k].val);
    }
}
static int headless_run(int frames, int every, const char *wavpath)
{
    FILE *wav = wavpath ? fopen(wavpath, "wb") : NULL; u32 wavn = 0;
    if (wav) { u8 hd[44] = { 0 }; fwrite(hd, 1, 44, wav); }
    for (int f = 0; f < frames; f++) {
        cps2_in[0] = cps2_in[1] = cps2_in[2] = 0xffff;
        static int first;
        while (first < nscript && script[first].frame + 400 < (u32)f) first++;
        for (int k = first; k < nscript && script[k].frame <= (u32)f; k++)
            if ((u32)f < script[k].frame + script[k].hold) cps2_in[script[k].port] &= ~script[k].mask;
        sound_set_sink(mixbuf, AFRAMES);
        { extern u32 m68k_irq_count[8]; static FILE *il; static u32 prev[8];
          do_actions(f);
          cps2_frame();
          if (irqlog) { if (!il) il = fopen(irqlog, "w");
            if (m68k_irq_count[4] != prev[4] || m68k_irq_count[6] != prev[6] || m68k_irq_count[2] - prev[2] != 1)
                fprintf(il, "%d irq2 %u irq4 %u irq6 %u\n", f, m68k_irq_count[2] - prev[2], m68k_irq_count[4] - prev[4], m68k_irq_count[6] - prev[6]);
            memcpy(prev, m68k_irq_count, sizeof prev); } }
        if (wav) { int n = sound_sink_count(); fwrite(mixbuf, 4, n, wav); wavn += n; }
        if (shotdir && every && (f % every) == every - 1) { char p[600]; snprintf(p, sizeof p, "%s/f%05d.bmp", shotdir, f + 1); save_bmp(p); }
    }
    if (wav) {
        u32 h[11] = { 0x46464952, 36 + wavn * 4, 0x45564157, 0x20746d66, 16, 0x00020001, SOUND_RATE, SOUND_RATE * 4, 0x00100004, 0x61746164, wavn * 4 };
        fseek(wav, 0, SEEK_SET); fwrite(h, 4, 11, wav); fclose(wav);
    }
    printf("ran %d frames, pc=%06x\n", frames, m.pc);
    return 0;
}

static void relaunch(const char *args)
{
    char exe[MAX_PATH], cmd[1024]; GetModuleFileName(NULL, exe, sizeof exe);
    snprintf(cmd, sizeof cmd, "\"%s\" %s", exe, args);
    STARTUPINFO si = { sizeof si }; PROCESS_INFORMATION pi;
    if (CreateProcess(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); running = 0; }
}

static void net_idle(const char *st)
{
    MSG msg;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) running = 0; TranslateMessage(&msg); DispatchMessage(&msg); }
    if (!running) { net_close(); exit(0); }
    static char last[200];
    if (strcmp(last, st)) { char t[260]; snprintf(t, sizeof t, "Alien vs. Predator (Capcom arcade) - %s", st); SetWindowText(hwnd, t); snprintf(last, sizeof last, "%s", st); }
    present();
    Sleep(10);
}

int main(int argc, char **argv)
{
    const char *romdir = "roms", *wavpath = NULL;
    int headless = 0, frames = 0, every = 0, hidden = 0, savenv = 0, hidden_w = 0, hidden_h = 0;
    const char *join_addr = NULL; int host_players = 0, local_players = 1, net_delay = 0, net_port = NET_PORT;
    {   /* run from the folder the exe is in, wherever it was started from */
        char p[MAX_PATH]; GetModuleFileName(NULL, p, sizeof p);
        char *s = strrchr(p, '\\'); if (s) { *s = 0; SetCurrentDirectory(p); }
    }
    cfg_load();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless") && i + 1 < argc) { headless = 1; frames = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--shots") && i + 2 < argc) { shotdir = argv[++i]; every = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wavpath = argv[++i];
        else if (!strcmp(argv[i], "--save-nv")) savenv = 1;
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) host_players = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--join") && i + 1 < argc) join_addr = argv[++i];
        else if (!strcmp(argv[i], "--local") && i + 1 < argc) local_players = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--delay") && i + 1 < argc) net_delay = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) net_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hashlog") && i + 1 < argc) hashlog = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--dumpram") && i + 2 < argc && nact < 64) { act[nact].frame = atoi(argv[++i]); snprintf(act[nact].path, 260, "%s", argv[++i]); nact++; }
        else if (!strcmp(argv[i], "--poke") && i + 1 < argc && nact < 64) { unsigned f, a2, v; int sz = 1; if (sscanf(argv[++i], "%u:%x:%x:%d", &f, &a2, &v, &sz) >= 3) { act[nact].frame = f; act[nact].addr = a2; act[nact].val = v; act[nact].size = sz; act[nact].path[0] = 0; nact++; } }
        else if (!strcmp(argv[i], "--irqlog") && i + 1 < argc) irqlog = argv[++i];
        else if (!strcmp(argv[i], "--test-size") && i + 2 < argc) { hidden_w = atoi(argv[++i]); hidden_h = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--qslog") && i + 1 < argc) { extern FILE *qs_log; qs_log = fopen(argv[++i], "w"); }
        else if (!strcmp(argv[i], "--find-hosts") && i + 1 < argc) {    /* test: list games announced on the networks */
            int secs = atoi(argv[++i]); char me[64]; int rad = 0; lan_best_address(me, sizeof me, &rad);
            printf("this PC: %s%s\n", me, rad ? " (Radmin VPN)" : "");
            if (lan_listen()) { printf("cannot listen\n"); return 1; }
            lan_game g[16]; int n = 0;
            for (int t = 0; t < secs * 10; t++) { Sleep(100); n = lan_poll(g, 16); }
            for (int k = 0; k < n; k++) printf("found: %s at %s:%d, %d of %d players\n", g[k].name, g[k].addr, g[k].port, g[k].joined, g[k].total);
            if (!n) printf("no games found\n");
            return 0;
        }
        else if (!strcmp(argv[i], "--pad-test") && i + 1 < argc) {      /* report what the controllers send */
            int secs = atoi(argv[++i]); pad_start();
            for (int k = 0; k < 4; k++) { char nm[64]; if (pad_name(k, nm, sizeof nm)) printf("player %d: %s\n", k + 1, nm); }
            fflush(stdout);
            u32 last[4] = { 0xffff, 0xffff, 0xffff, 0xffff }; int known[4] = { 0, 0, 0, 0 };
            for (int t = 0; t < secs * 100; t++) {
                Sleep(10);
                for (int k = 0; k < 4; k++) { char nm[64]; int u = pad_name(k, nm, sizeof nm);
                    if (u != known[k]) { printf("%6.2fs player %d: %s\n", t / 100.0, k + 1, u ? nm : "disconnected"); fflush(stdout); known[k] = u; last[k] = 0xffff; } }
                for (int k = 0; k < 4; k++) {
                    char nm[64];
                    if (!pad_name(k, nm, sizeof nm)) continue;
                    u32 g = pad_bits(k);
                    if (g == last[k]) continue;
                    last[k] = g;
                    printf("%6.2fs player %d (%s): %03x =%s%s%s%s%s%s%s%s%s\n", t / 100.0, k + 1, nm, g,
                           g & 8 ? " UP" : "", g & 4 ? " DOWN" : "", g & 2 ? " LEFT" : "", g & 1 ? " RIGHT" : "", g & 0x10 ? " ATTACK" : "",
                           g & 0x20 ? " JUMP" : "", g & 0x40 ? " SHOOT" : "", g & 0x100 ? " START" : "", g & 0x200 ? " COIN" : "");
                    fflush(stdout);
                }
            }
            return 0;
        }
        else if (!strcmp(argv[i], "--roms") && i + 1 < argc) romdir = argv[++i];
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) cfg_scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fullscreen")) cfg_fullscreen = 1;
        else if (!strcmp(argv[i], "--hidden-window") && i + 1 < argc) hidden = atoi(argv[++i]);   /* test: window path without showing it */
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) {
            FILE *sf = fopen(argv[++i], "r"); unsigned a, b, c, d;
            if (sf) { while (nscript < 200000 && fscanf(sf, "%u:%u:%x:%u", &a, &b, &c, &d) == 4) { script[nscript].frame = a; script[nscript].port = b; script[nscript].mask = c; script[nscript].hold = d; nscript++; } fclose(sf); }
        }
        else if (!strcmp(argv[i], "--press") && i + 1 < argc && nscript < 1024) {
            unsigned a, b, c, d = 8;
            if (sscanf(argv[++i], "%u:%u:%x:%u", &a, &b, &c, &d) >= 3) { script[nscript].frame = a; script[nscript].port = b; script[nscript].mask = c; script[nscript].hold = d; nscript++; }
        }
    }
    for (int i = 1; i + 3 < argc; i++)
        if (!strcmp(argv[i], "--import")) {             /* --import avsp.zip qsound_hle.zip outdir */
            char err[512] = "";
            int r = rom_import(argv[i + 1], argv[i + 2], argv[i + 3], err, sizeof err);
            if (r) fprintf(stderr, "%s\n", err); else printf("game data ready\n");
            return r ? 2 : 0;
        }
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--audio-selftest")) {     /* tones through the output converter, captured, no device */
            FILE *cf = fopen(argv[i + 1], "wb"); audio_capture(cf); audio_open_test();
            s16 buf[400 * 2]; double ph1 = 0, ph2 = 0;
            for (int blk = 0; blk < 300; blk++) {
                for (int k = 0; k < 400; k++) { buf[k * 2] = (s16)(8000 * sin(ph1)); buf[k * 2 + 1] = (s16)(8000 * sin(ph2)); ph1 += 2 * M_PI * 1000 / 24038.4615; ph2 += 2 * M_PI * 9000 / 24038.4615; }
                audio_push(buf, 400);
            }
            fclose(cf); return 0;
        }
    for (int i = 1; i + 3 < argc; i++)
        if (!strcmp(argv[i], "--qsreplay")) { extern int sound_replay(const char *, const char *, double); extern int sound_init(const char *);
            sound_init(romdir); return sound_replay(argv[i + 1], argv[i + 2], atof(argv[i + 3])); }
    if (cps2_init(romdir) < 0) {
        if (headless) return 1;
        /* first run: build the game data from the ROM zips (next to the game, or picked by the player) */
        char za[MAX_PATH] = "avsp.zip", zq[MAX_PATH] = "qsound_hle.zip", err[512] = "";
        if (GetFileAttributes(za) == INVALID_FILE_ATTRIBUTES || GetFileAttributes(zq) == INVALID_FILE_ATTRIBUTES) {
            MessageBox(NULL, "This game needs your own arcade ROM files:\n\n  avsp.zip  (Alien vs. Predator)\n  qsound_hle.zip  (QSound sound chip)\n\nPick them in the next two windows.", "Alien vs. Predator (Capcom arcade)", MB_OK | MB_ICONINFORMATION);
            for (int k = 0; k < 2; k++) {
                char *dst = k ? zq : za; OPENFILENAME of = { sizeof of };
                dst[0] = 0; of.lpstrFile = dst; of.nMaxFile = MAX_PATH; of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
                of.lpstrFilter = "ZIP files\0*.zip\0"; of.lpstrTitle = k ? "Pick qsound_hle.zip" : "Pick avsp.zip";
                if (!GetOpenFileName(&of)) return 1;
            }
        }
        if (rom_import(za, zq, romdir, err, sizeof err) || cps2_init(romdir) < 0) {
            MessageBox(NULL, err[0] ? err : "The game data could not be built.", "Alien vs. Predator (Capcom arcade)", MB_OK | MB_ICONERROR);
            return 1;
        }
    }    if (headless) { int rc = headless_run(frames, every, wavpath); if (savenv) cps2_nvram_save(); return rc; }

    WNDCLASS wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandle(NULL); wc.lpszClassName = "avsp";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.hIcon = LoadIcon(wc.hInstance, MAKEINTRESOURCE(1));
    RegisterClass(&wc);
    RECT r = { 0, 0, SCR_W * cfg_scale, SCR_W * cfg_scale * 3 / 4 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    hwnd = CreateWindow("avsp", "Alien vs. Predator (Capcom arcade)", WS_OVERLAPPEDWINDOW | (hidden ? 0 : WS_VISIBLE), CW_USEDEFAULT, CW_USEDEFAULT,
                        r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    if (hidden && hidden_w) {           /* test: same client size as a fullscreen run */
        RECT rr = { 0, 0, hidden_w, hidden_h }; AdjustWindowRect(&rr, WS_OVERLAPPEDWINDOW, FALSE);
        SetWindowPos(hwnd, NULL, 0, 0, rr.right - rr.left, rr.bottom - rr.top, SWP_NOMOVE | SWP_NOZORDER);
    }
    gl_init(hwnd);
    if (cfg_fullscreen && !hidden) set_fullscreen(1);
    if (cfg_three && !join_addr) {                      /* settings.ini three_players = 1 */
        u8 nv[128]; cps2_nvram_get(nv); nv[4] = 0; nv[52] = 0; cps2_nvram_set(nv);
    }
    int online = 0;
    if (local_players < 1) local_players = 1;
    if (local_players > 3) local_players = 3;
    if (!net_delay) net_delay = cfg_net_delay;
    if (host_players > 0 || join_addr) {
        u8 nv[128];
        cps2_nvram_get(nv);
        if (host_players > 0) { nv[4] = 0; nv[52] = 0; cps2_nvram_set(nv); }   /* online: 3 players, own coin slot each */
        int rc2 = host_players > 0 ? net_host(net_port, host_players > 3 ? 3 : host_players, local_players, net_delay, nv, net_idle)
                                   : net_join(join_addr, net_port, local_players, nv, net_idle);
        if (rc2) { MessageBox(hwnd, "Could not start online play (network port in use or address not found).", "Alien vs. Predator (Capcom arcade)", MB_OK | MB_ICONERROR); return 1; }
        if (join_addr) cps2_nvram_set(nv);               /* everyone plays with the host's game settings */
        online = 1;
    }
    if (!hidden) { menubar = mp_build_menu(online); if (!cfg_fullscreen) SetMenu(hwnd, menubar); }
    if (join_addr) snprintf(cfg_last_host, sizeof cfg_last_host, "%s", join_addr);
    pad_start();
    LARGE_INTEGER freq, t0, t; QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
    double next = 0, period = 1.0 / 59.637;
    timeBeginPeriod(1);
    if (hidden) cfg_volume = 0;                     /* self-test: exercise the device silently */
    audio_set_volume(cfg_volume);
    audio_open();
    FILE *capf = (hidden && wavpath) ? fopen(wavpath, "wb") : NULL;
    audio_capture(capf);
    while (running) {
        if (hidden && (int)cps2_frame_no >= hidden) break;
        MSG msg;
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) running = 0; TranslateMessage(&msg); DispatchMessage(&msg); }
        if (pad_take_changed() && menubar) mp_refresh_controllers(hwnd);
        if (menu_cmd) {
            int c = menu_cmd; menu_cmd = 0;
            if (c == IDM_LEAVE) relaunch("");
            else {
                mp_choice mc;
                if (mp_dialog(hwnd, c == IDM_JOIN, NET_PORT, cfg_net_delay, cfg_last_host, &mc)) {
                    char args[256];
                    if (mc.mode == MP_HOST) snprintf(args, sizeof args, "--host %d --local %d --port %d --delay %d", mc.total, mc.local, mc.port, mc.delay);
                    else { snprintf(args, sizeof args, "--join %s --port %d --local %d", mc.addr, mc.port, mc.local); snprintf(cfg_last_host, sizeof cfg_last_host, "%s", mc.addr); }
                    if (mc.mode == MP_HOST && mc.delay) cfg_net_delay = mc.delay;
                    relaunch(args);
                }
                QueryPerformanceCounter(&t); next = (double)(t.QuadPart - t0.QuadPart) / freq.QuadPart;
            }
            if (!running) break;
        }
        if (!paused) {
            if (online) {
                u32 lp[3], sys, slots[3], gsys, mine[3] = { 0, 0, 0 };
                local_input(lp, &sys);
                script_local(cps2_frame_no + net_delay, lp);
                for (int k = 0; k < net_local_count(); k++) mine[k] = lp[k];
                int waited = 0;
                while (!net_frame(cps2_frame_no, mine, sys, slots, &gsys)) {      /* someone's controls are late */
                    MSG msg;
                    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) running = 0; TranslateMessage(&msg); DispatchMessage(&msg); }
                    if (!running) break;
                    Sleep(1); waited = 1;
                }
                if (!running) break;
                if (waited) { QueryPerformanceCounter(&t); next = (double)(t.QuadPart - t0.QuadPart) / freq.QuadPart; net_waits++; }
                compose_input(slots, gsys);
                if (cps2_frame_no % 120 == 0) net_report_hash(cps2_frame_no, state_hash());
                if (cps2_frame_no % 30 == 0) { char tt[260]; snprintf(tt, sizeof tt, "Alien vs. Predator (Capcom arcade) - %s", net_status()); SetWindowText(hwnd, tt); }
                if (hashlog) { if (cps2_frame_no % 120 == 0) fprintf(hashlog, "%u %08x" "\n", cps2_frame_no, state_hash()); }
            } else {
                read_input();
                for (int k = 0; k < nscript; k++)       /* test scripts also drive the window */
                    if (cps2_frame_no >= script[k].frame && cps2_frame_no < script[k].frame + script[k].hold) cps2_in[script[k].port] &= ~script[k].mask;
            }
            sound_set_sink(mixbuf, AFRAMES);
            cps2_frame();
            audio_push(mixbuf, sound_sink_count());
            if (shotdir && every && cps2_frame_no % every == 0) { char sp2[600]; snprintf(sp2, sizeof sp2, "%s/f%05u.bmp", shotdir, cps2_frame_no); save_bmp(sp2); }
            if (capf) { static FILE *cf; if (!cf) { char p2[600]; snprintf(p2, sizeof p2, "%s.chip", wavpath); cf = fopen(p2, "wb"); } fwrite(mixbuf, 4, sound_sink_count(), cf); fflush(cf); }
        }
        /* if drawing ever falls behind, skip drawing (never the game or its sound) until caught up */
        LARGE_INTEGER pn; QueryPerformanceCounter(&pn);
        double behind = (double)(pn.QuadPart - t0.QuadPart) / freq.QuadPart - (next + period);
        if (behind > period && skipped < 4) { skipped++; skipped_total++; }
        else { skipped = 0;
        { LARGE_INTEGER p0, p1; QueryPerformanceCounter(&p0); present(); QueryPerformanceCounter(&p1);
          double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / freq.QuadPart; perf_sum += ms; if (ms > perf_max) perf_max = ms; perf_n++; } }
        next += period;
        for (;;) {
            QueryPerformanceCounter(&t);
            double now = (double)(t.QuadPart - t0.QuadPart) / freq.QuadPart;
            if (now >= next) { if (now - next > 0.004) late_frames++; if (now - next > 0.25) next = now; break; }
            if (next - now > 0.002) Sleep(1);
        }
    }
    timeEndPeriod(1);
    {
        FILE *lf = fopen("avsp.log", "w"); RECT rc; GetClientRect(hwnd, &rc);
        if (lf) {
            audio_log(lf);
            fprintf(lf, "video: %s, window %ldx%ld, draw avg %.2f ms max %.2f ms, late frames %d of %d, skipped draws %d\n", gl_ok() ? "OpenGL" : "GDI", rc.right, rc.bottom, perf_n ? perf_sum / perf_n : 0, perf_max, late_frames, perf_n, skipped_total);
            fclose(lf);
        }
        if (capf) fclose(capf);
    }
    if (online) { if (hashlog) fclose(hashlog); printf("online: %s, waited %d times\n", net_status(), net_waits); net_close(); }
    if (hidden) { printf("window path ok: %u frames", cps2_frame_no); return 0; }
    if (!join_addr) cps2_nvram_save();             /* a joining PC keeps its own settings file */
    cfg_save();
    return 0;
}
