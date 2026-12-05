#ifndef MPMENU_H
#define MPMENU_H
#include <windows.h>
enum { MP_NONE, MP_HOST, MP_JOIN };
typedef struct { int mode, total, local, port, delay; char addr[64]; } mp_choice;
HMENU mp_build_menu(int online);
void  mp_refresh_controllers(HWND hwnd);       /* rebuild the Controllers menu (after a change or a plug/unplug) */
int   mp_dialog(HWND owner, int join, int port, int delay, const char *last_host, mp_choice *out);
#endif
