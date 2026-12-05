/* Game controllers of every kind (Xbox, PlayStation 3/4/5, Switch Pro and Joy-Con,
   8BitDo, Stadia, Steam, Logitech and generic USB pads ...) through SDL3's gamepad
   layer, which knows their button layouts.  SDL runs on its own thread so it never
   touches the game window.  Controllers become players 1, 2, 3 in the order they
   are connected, whatever the brand; a player's slot is kept free if their
   controller drops out, and taken back when one is connected again. */
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "pad.h"

#define MAXP PAD_SLOTS
typedef struct { SDL_JoystickID id; SDL_Gamepad *g; u32 bits; char name[64]; int used; } Slot;
static Slot slot[MAXP];
static CRITICAL_SECTION cs;
static volatile int started, ready;
static volatile LONG changed;
int pad_take_changed(void) { return InterlockedExchange(&changed, 0); }

static u32 read_bits(SDL_Gamepad *g)
{
    u32 p = 0;
    int lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > 12000) p |= 1;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -12000) p |= 2;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > 12000) p |= 4;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -12000) p |= 8;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_WEST)) p |= 0x10;     /* Square / X: attack */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH)) p |= 0x20;    /* Cross / A: jump */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST)) p |= 0x40;     /* Circle / B: shoot */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_NORTH)) p |= 0x40;    /* Triangle / Y: shoot */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START)) p |= 0x100;   /* Options / Start / + */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK)) p |= 0x200;    /* Create / Back / - : coin */
    return p;
}

static void add(SDL_JoystickID id)
{
    SDL_Gamepad *g = SDL_OpenGamepad(id);
    if (!g) return;
    EnterCriticalSection(&cs);
    for (int i = 0; i < MAXP; i++)
        if (!slot[i].used) {
            slot[i].used = 1; slot[i].id = id; slot[i].g = g; slot[i].bits = 0;
            const char *n = SDL_GetGamepadName(g);
            snprintf(slot[i].name, sizeof slot[i].name, "%s", n ? n : "controller");
            SDL_SetGamepadPlayerIndex(g, i);                 /* lights the slot number on pads that have one */
            InterlockedExchange(&changed, 1);
            g = NULL; break;
        }
    LeaveCriticalSection(&cs);
    if (g) SDL_CloseGamepad(g);                              /* more controllers than players */
}

static void removed(SDL_JoystickID id)
{
    EnterCriticalSection(&cs);
    for (int i = 0; i < MAXP; i++)
        if (slot[i].used && slot[i].id == id) { SDL_CloseGamepad(slot[i].g); memset(&slot[i], 0, sizeof slot[i]); InterlockedExchange(&changed, 1); }
    LeaveCriticalSection(&cs);
}

static DWORD WINAPI pad_thread(LPVOID arg)
{
    (void)arg;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) { ready = -1; return 0; }
    ready = 1;
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) add(e.gdevice.which);
            else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) removed(e.gdevice.which);
        }
        SDL_UpdateGamepads();
        EnterCriticalSection(&cs);
        for (int i = 0; i < MAXP; i++) if (slot[i].used) slot[i].bits = read_bits(slot[i].g);
        LeaveCriticalSection(&cs);
        SDL_Delay(2);
    }
    return 0;
}

void pad_start(void)
{
    if (started) return;
    started = 1;
    InitializeCriticalSection(&cs);
    CloseHandle(CreateThread(NULL, 0, pad_thread, NULL, 0, NULL));
    for (int t = 0; t < 200 && !ready; t++) Sleep(5);       /* let already-connected pads appear */
    Sleep(150);
}

u32 pad_bits(int player)
{
    if (!started || player < 0 || player >= MAXP) return 0;
    EnterCriticalSection(&cs); u32 b = slot[player].used ? slot[player].bits : 0; LeaveCriticalSection(&cs);
    return b;
}

int pad_name(int player, char *out, int n)
{
    if (!started || player < 0 || player >= MAXP) return 0;
    EnterCriticalSection(&cs); int u = slot[player].used; if (u) snprintf(out, n, "%s", slot[player].name); LeaveCriticalSection(&cs);
    return u;
}
