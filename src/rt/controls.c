/* Which device drives which player (the Controllers menu, saved in settings.ini).
   Each player: automatic, keyboard 1 (arrows + Z X C), keyboard 2 (T F G H + A S D),
   or controller N.  Two controllers of the same model are two different slots, so
   every player can use the same kind.  A device belongs to one player: picking it
   for one player puts anyone else who had picked it back on automatic.
   Automatic: player 1 = keyboard 1 + the first free controller,
              player 2 = keyboard 2 + the next free controller,
              player 3 = the next free controller. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "controls.h"
#include "pad.h"

ctl_choice ctl_player[CTL_PLAYERS];

static int taken_by_choice(int kind, int pad, int except)
{
    for (int p = 0; p < CTL_PLAYERS; p++)
        if (p != except && ctl_player[p].kind == kind && (kind != CTL_PAD || ctl_player[p].pad == pad)) return 1;
    return 0;
}

void ctl_resolve_all(int kb[CTL_PLAYERS], int padof[CTL_PLAYERS])
{
    int used[PAD_SLOTS] = { 0 };
    int kbused[3] = { 0 };
    for (int p = 0; p < CTL_PLAYERS; p++) {           /* explicit picks first */
        kb[p] = 0; padof[p] = -1;
        if (ctl_player[p].kind == CTL_KB1) { kb[p] = 1; kbused[1] = 1; }
        if (ctl_player[p].kind == CTL_KB2) { kb[p] = 2; kbused[2] = 1; }
        if (ctl_player[p].kind == CTL_PAD) { padof[p] = ctl_player[p].pad; if (padof[p] < PAD_SLOTS) used[padof[p]] = 1; }
    }
    for (int p = 0; p < CTL_PLAYERS; p++) {           /* then automatic players, in player order */
        if (ctl_player[p].kind != CTL_AUTO) continue;
        if (p < 2 && !kbused[p + 1]) { kb[p] = p + 1; kbused[p + 1] = 1; }
        for (int s = 0; s < PAD_SLOTS; s++) {
            char n[8];
            if (!used[s] && pad_name(s, n, sizeof n)) { used[s] = 1; padof[p] = s; break; }
        }
    }
}

void ctl_choose(int player, int kind, int pad)
{
    if (player < 0 || player >= CTL_PLAYERS) return;
    if (kind != CTL_AUTO && taken_by_choice(kind, pad, player))
        for (int p = 0; p < CTL_PLAYERS; p++)
            if (p != player && ctl_player[p].kind == kind && (kind != CTL_PAD || ctl_player[p].pad == pad)) ctl_player[p].kind = CTL_AUTO;
    ctl_player[player].kind = kind;
    ctl_player[player].pad = kind == CTL_PAD ? pad : 0;
}

void ctl_to_text(int player, char *out, int n)
{
    const ctl_choice *c = &ctl_player[player];
    if (c->kind == CTL_KB1) snprintf(out, n, "keyboard");
    else if (c->kind == CTL_KB2) snprintf(out, n, "keyboard2");
    else if (c->kind == CTL_PAD) snprintf(out, n, "controller %d", c->pad + 1);
    else snprintf(out, n, "auto");
}

void ctl_from_text(int player, const char *t)
{
    while (*t == ' ' || *t == '\t') t++;
    if (!strncmp(t, "keyboard2", 9)) ctl_choose(player, CTL_KB2, 0);
    else if (!strncmp(t, "keyboard", 8)) ctl_choose(player, CTL_KB1, 0);
    else if (!strncmp(t, "controller", 10)) { int k = atoi(t + 10); if (k >= 1 && k <= PAD_SLOTS) ctl_choose(player, CTL_PAD, k - 1); }
    else ctl_choose(player, CTL_AUTO, 0);
}

/* "keyboard + Controller 1 (DualSense Wireless Controller)": what a player uses right now */
void ctl_describe(int player, char *out, int n)
{
    int kb[CTL_PLAYERS], pd[CTL_PLAYERS]; char name[64];
    ctl_resolve_all(kb, pd);
    const char *kbs = kb[player] == 1 ? "keyboard" : kb[player] == 2 ? "keyboard 2" : NULL;
    if (pd[player] >= 0 && pad_name(pd[player], name, sizeof name))
        snprintf(out, n, "%s%sController %d (%s)", kbs ? kbs : "", kbs ? " + " : "", pd[player] + 1, name);
    else if (kbs) snprintf(out, n, "%s", kbs);
    else if (ctl_player[player].kind == CTL_PAD) snprintf(out, n, "Controller %d (not connected)", ctl_player[player].pad + 1);
    else snprintf(out, n, "nothing yet - connect a controller");
}
