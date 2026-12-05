/* The Multiplayer menu: Host and Join dialogs.  Choosing one restarts the game
   in online mode (an online game has to start from power-on on every PC). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../../res/resource.h"
#include "lan.h"
#include "mpmenu.h"
#include "controls.h"
#include "pad.h"

static HMENU ctlmenu;

static mp_choice ch;
static char last_host[64];
static int edited;

static void fill_combo(HWND d, int id, int from, int to, int sel)
{
    for (int v = from; v <= to; v++) { char t[8]; snprintf(t, sizeof t, "%d", v); SendDlgItemMessage(d, id, CB_ADDSTRING, 0, (LPARAM)t); }
    SendDlgItemMessage(d, id, CB_SETCURSEL, sel - from, 0);
}
static int combo_val(HWND d, int id, int from) { return (int)SendDlgItemMessage(d, id, CB_GETCURSEL, 0, 0) + from; }

static INT_PTR CALLBACK host_proc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        fill_combo(d, IDC_TOTAL, 2, 3, 3);
        fill_combo(d, IDC_LOCAL, 1, 3, 1);
        char a[64]; int radmin = 0; lan_best_address(a, sizeof a, &radmin);
        SetDlgItemText(d, IDC_ADDR, a);
        SetDlgItemText(d, IDC_NOTE, radmin ? "Radmin VPN found: the others will see this game in their Join list."
                                           : "No Radmin VPN found: this is your network address. Players on other networks need Radmin VPN or a forwarded UDP port.");
        SetDlgItemInt(d, IDC_PORT, ch.port, FALSE); SetDlgItemInt(d, IDC_DELAY, ch.delay, FALSE);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_COPY) {
            char a[64]; GetDlgItemText(d, IDC_ADDR, a, sizeof a);
            if (OpenClipboard(d)) {
                EmptyClipboard(); HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, strlen(a) + 1);
                memcpy(GlobalLock(g), a, strlen(a) + 1); GlobalUnlock(g); SetClipboardData(CF_TEXT, g); CloseClipboard();
            }
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) {
            ch.mode = MP_HOST; ch.total = combo_val(d, IDC_TOTAL, 2); ch.local = combo_val(d, IDC_LOCAL, 1);
            if (ch.local >= ch.total) ch.local = ch.total - 1;
            ch.port = GetDlgItemInt(d, IDC_PORT, NULL, FALSE); ch.delay = GetDlgItemInt(d, IDC_DELAY, NULL, FALSE);
            EndDialog(d, 1); return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        break;
    }
    return FALSE;
}

static lan_game found[16]; static int nfound;
static INT_PTR CALLBACK join_proc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        fill_combo(d, IDC_LOCAL, 1, 2, 1);
        SetDlgItemText(d, IDC_ADDR, last_host);
        SetDlgItemInt(d, IDC_PORT, ch.port, FALSE);
        edited = 0; nfound = 0;
        if (lan_listen()) SetDlgItemText(d, IDC_FOUND, "Games found: (search not available - another copy is already searching)");
        SetTimer(d, 1, 300, NULL);
        return TRUE;
    case WM_TIMER: {
        lan_game g[16]; int n = lan_poll(g, 16);
        int changed = n != nfound;
        for (int i = 0; i < n && !changed; i++) if (strcmp(g[i].addr, found[i].addr) || g[i].joined != found[i].joined) changed = 1;
        if (changed) {
            int sel = (int)SendDlgItemMessage(d, IDC_LIST, LB_GETCURSEL, 0, 0);
            SendDlgItemMessage(d, IDC_LIST, LB_RESETCONTENT, 0, 0);
            for (int i = 0; i < n; i++) {
                char t[160]; snprintf(t, sizeof t, "%s  -  %s%s  -  %d of %d players", g[i].name, g[i].addr, g[i].radmin ? " (Radmin)" : "", g[i].joined, g[i].total);
                SendDlgItemMessage(d, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)t);
            }
            memcpy(found, g, sizeof g); nfound = n;
            if (n) {
                if (sel < 0 || sel >= n) sel = 0;
                SendDlgItemMessage(d, IDC_LIST, LB_SETCURSEL, sel, 0);
                if (!edited) { SetDlgItemText(d, IDC_ADDR, found[sel].addr); SetDlgItemInt(d, IDC_PORT, found[sel].port, FALSE); edited = 0; }
            }
        }
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_SELCHANGE) {
            int sel = (int)SendDlgItemMessage(d, IDC_LIST, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < nfound) { SetDlgItemText(d, IDC_ADDR, found[sel].addr); SetDlgItemInt(d, IDC_PORT, found[sel].port, FALSE); edited = 0; }
            return TRUE;
        }
        if (LOWORD(wp) == IDC_ADDR && HIWORD(wp) == EN_CHANGE && GetFocus() == GetDlgItem(d, IDC_ADDR)) { edited = 1; return TRUE; }
        if (LOWORD(wp) == IDOK) {
            GetDlgItemText(d, IDC_ADDR, ch.addr, sizeof ch.addr);
            if (!ch.addr[0]) { MessageBox(d, "Type the host's address, or wait for the game to appear in the list.", "Join a game", MB_OK); return TRUE; }
            ch.mode = MP_JOIN; ch.local = combo_val(d, IDC_LOCAL, 1); ch.port = GetDlgItemInt(d, IDC_PORT, NULL, FALSE);
            KillTimer(d, 1); lan_listen_stop(); EndDialog(d, 1); return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { KillTimer(d, 1); lan_listen_stop(); EndDialog(d, 0); return TRUE; }
        break;
    }
    return FALSE;
}

int mp_dialog(HWND owner, int join, int port, int delay, const char *lasthost, mp_choice *out)
{
    memset(&ch, 0, sizeof ch);
    ch.port = port; ch.delay = delay;
    snprintf(last_host, sizeof last_host, "%s", lasthost ? lasthost : "");
    INT_PTR r = DialogBoxParam(GetModuleHandle(NULL), MAKEINTRESOURCE(join ? IDD_JOIN : IDD_HOST), owner, join ? join_proc : host_proc, 0);
    if (r != 1) return 0;
    *out = ch;
    return 1;
}

HMENU mp_build_menu(int online)
{
    HMENU bar = CreateMenu(), mp = CreatePopupMenu();
    AppendMenu(mp, MF_STRING, IDM_HOST, "&Host a game...");
    AppendMenu(mp, MF_STRING, IDM_JOIN, "&Join a game...");
    if (online) { AppendMenu(mp, MF_SEPARATOR, 0, NULL); AppendMenu(mp, MF_STRING, IDM_LEAVE, "&Leave and play offline"); }
    AppendMenu(bar, MF_POPUP, (UINT_PTR)mp, "&Multiplayer");
    ctlmenu = CreatePopupMenu();
    AppendMenu(bar, MF_POPUP, (UINT_PTR)ctlmenu, "&Controllers");
    mp_refresh_controllers(NULL);
    return bar;
}

void mp_refresh_controllers(HWND hwnd)
{
    if (!ctlmenu) return;
    while (GetMenuItemCount(ctlmenu) > 0) DeleteMenu(ctlmenu, 0, MF_BYPOSITION);
    static const char *autotext[3] = { "Automatic: keyboard + the first free controller", "Automatic: keyboard 2 + the next free controller", "Automatic: the next free controller" };
    for (int pl = 0; pl < CTL_PLAYERS; pl++) {
        ctl_choice cur = ctl_player[pl];
        UINT base = IDM_CTRL + pl * 32;
        HMENU sub = CreatePopupMenu();
        AppendMenu(sub, MF_STRING | (cur.kind == CTL_AUTO ? MF_CHECKED : 0), base + 0, autotext[pl]);
        AppendMenu(sub, MF_STRING | (cur.kind == CTL_KB1 ? MF_CHECKED : 0), base + 1, "Keyboard (arrows, Z X C)");
        AppendMenu(sub, MF_STRING | (cur.kind == CTL_KB2 ? MF_CHECKED : 0), base + 2, "Keyboard 2 (T F G H, A S D)");
        AppendMenu(sub, MF_SEPARATOR, 0, NULL);
        int shown = 0;
        for (int k = 0; k < PAD_SLOTS; k++) {
            char name[64]; int have = pad_name(k, name, sizeof name), mine = cur.kind == CTL_PAD && cur.pad == k;
            if (!have && !mine) continue;
            char t[200]; snprintf(t, sizeof t, "Controller %d: %s", k + 1, have ? name : "(not connected)");
            AppendMenu(sub, MF_STRING | (mine ? MF_CHECKED : 0), base + 3 + k, t);
            shown++;
        }
        if (!shown) AppendMenu(sub, MF_STRING | MF_GRAYED, 0, "(no controller connected)");
        char now[200], label[260];
        ctl_describe(pl, now, sizeof now);
        snprintf(label, sizeof label, "Player &%d:  %s", pl + 1, now);
        AppendMenu(ctlmenu, MF_POPUP, (UINT_PTR)sub, label);
    }
    AppendMenu(ctlmenu, MF_SEPARATOR, 0, NULL);
    AppendMenu(ctlmenu, MF_STRING | MF_GRAYED, 0, "Start and coin keys: 1/5 player 1, 2/6 player 2, 3/7 player 3");
    AppendMenu(ctlmenu, MF_STRING | MF_GRAYED, 0, "Online: players on this PC are numbered from 1 here");
    if (hwnd) DrawMenuBar(hwnd);
}
