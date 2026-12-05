#ifndef CONTROLS_H
#define CONTROLS_H
#define CTL_PLAYERS 3
enum { CTL_AUTO, CTL_KB1, CTL_KB2, CTL_PAD };
typedef struct { int kind, pad; } ctl_choice;
extern ctl_choice ctl_player[CTL_PLAYERS];
/* per player: kb = 0 none, 1 keyboard 1, 2 keyboard 2; padof = controller slot or -1 */
void ctl_resolve_all(int kb[CTL_PLAYERS], int padof[CTL_PLAYERS]);
void ctl_choose(int player, int kind, int pad);
void ctl_to_text(int player, char *out, int n);         /* settings.ini: auto, keyboard, keyboard2, controller 2 */
void ctl_from_text(int player, const char *t);
void ctl_describe(int player, char *out, int n);
#endif
