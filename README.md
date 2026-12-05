# Alien vs. Predator (Capcom arcade) — PC native

Capcom's 1994 arcade game (CPS2 board, set `avsp`, Europe 940520) running as a Windows program.
The game's own 68000 and Z80 code is translated to C ahead of time; the arcade board is replaced by PC code.
No game data is included: you supply your own `avsp.zip` and `qsound_hle.zip`.

| | |
|---|---|
| ![Title screen](docs/title.png) | ![Character select](docs/select.png) |
| ![Alien Queen fight](docs/queen.png) | ![Power Loader fight](docs/powerloader.png) |

Features: up to 3 players on one PC or online (LAN and Radmin VPN, games found automatically), any brand of controller, QSound audio, sharp / smooth / scanline picture, fullscreen.

## Install

Run `AvP-Capcom-Arcade-Setup.exe`. It asks for your own `avsp.zip` (the Alien vs. Predator ROM set) and `qsound_hle.zip` (the QSound sound chip), copies them into the game folder and builds the game data from them. Nothing else is needed: no Python, no emulator.

Without the installer: put `avsp.zip` and `qsound_hle.zip` next to `avsp.exe` and start it; on first start it builds the `roms` folder by itself (or asks you to pick the two files).

The installer is built with Inno Setup: `ISCC installervsp.iss`.

## Play

Any controller works: Xbox, PlayStation 3/4/5, Switch Pro and Joy-Con, 8BitDo, Logitech, Steam and other USB or Bluetooth pads.
The **Controllers** menu at the top of the window sets which device each player uses: Automatic (controllers become players 1, 2, 3 in the order they are switched on, whatever the brand), keyboard, keyboard 2, or a specific controller. Two controllers of the same model are separate entries, so all three players can use the same kind.

| | Keyboard player 1 | Keyboard player 2 | Controller |
|---|---|---|---|
| Move | Arrow keys | T F G H | D-pad / left stick |
| Attack | Z or Left Ctrl | A | Square / X (left face button) |
| Jump | X or Left Alt | S | Cross / A (bottom face button) |
| Shoot | C or Space | D | Circle / B or Triangle / Y |
| Start | 1 | 2 (3 for player 3) | Options / Start / + |
| Coin | 5 | 6 (7 for player 3) | Create / Back / - |

| Key | Does |
|---|---|
| F11 or Alt+Enter | Fullscreen |
| F5 | Picture: sharp, smooth, scanlines |
| F6 | 4:3 like the arcade monitor, or square pixels |
| F2 | Operator test menu (game settings, saved in `avsp.nv`) |
| 9 | Service credit |
| P | Pause |
| F12 | Screenshot |
| Esc | Quit |

Settings are kept in `settings.ini`.

The title and demo screens are silent, as in the arcade (factory setting "Demo Sound: Off"); sound starts with the first coin.
To change it, or to switch to 3 players: F2, Configuration, System.
`avsp.log` (written on exit) records the sound device result, underruns and drawing times.

## More players

The game itself allows up to 3 players. `settings.ini` has `three_players = 1` (each player gets their own coin and start); set it to 0 for the arcade's 2-player setting.

**Same PC:** each controller is its own player, in the order they were switched on; the keyboard can stand in for players 1 and 2.

**Online (LAN, Radmin VPN, or the internet):** every PC needs this folder with its own `avsp.zip` and `qsound_hle.zip`.

1. One person opens the **Multiplayer** menu in the game window and picks **Host a game**: choose 2 or 3 players in total and how many sit at this PC. The dialog shows this PC's address (the Radmin VPN one when Radmin is running) with a Copy button. Windows may ask to allow the game through the firewall: allow it.
2. Everyone else picks **Multiplayer > Join a game**. Games hosted on the same network or the same Radmin VPN network appear in the list by themselves and fill in the address; you can also type any address.
3. The game restarts on every PC and begins at the same moment once everyone has joined. Each player inserts their own coin and presses start.

`HOST.bat` and `JOIN.bat` do the same from a command window. **Multiplayer > Leave and play offline** returns to a normal game.

Only the controls travel over the network; every PC runs the whole game, so it plays at full quality. `net_delay` in `settings.ini` sets how many frames controls are held back to hide the network delay: 2 for the same city, 3 (default) for the same country, 4 or more for further away. The title bar shows who is connected, and "OUT OF SYNC" if the PCs ever stop matching. Over the internet without Radmin, the host must forward UDP port 7845.

## Build

Needs gcc (MinGW-w64), mingw32-make, Python 3, and SDL3 from MSYS2 (`pacman -S mingw-w64-x86_64-sdl3`, expected in `C:/msys64/mingw64`).

```
python tools/extract.py avsp.zip qsound_hle.zip roms
mingw32-make gen
mingw32-make -j16
```

## How it is put together

| Part | What it is |
|---|---|
| `tools/extract.py` | Unpacks the ROM zips, decrypts the CPS2 program, lays out the graphics |
| `tools/recomp68k.py` | 68000 machine code to C (`src/gen/g_*.c`), one C function per block |
| `tools/recompz80.py` | Z80 sound program to C (`src/gen/z80prog.c`) |
| `src/rt/m68k.*`, `z80.h` | CPU state, memory access, block dispatcher, interrupts |
| `src/rt/cps2.c` | Board: memory map, timing, interrupts, save chip |
| `src/rt/video.c` | Three tile layers, sprites with priority, palette |
| `src/rt/sound.c` | Sound board: Z80 side and the QSound mixer |
| `src/rt/audio.c` | Sound output: 48 kHz conversion and buffering |
| `src/rt/glpresent.c` | Puts the picture on screen with OpenGL (sharp, smooth, scanlines) |
| `src/rt/pad.c` | Controllers of every brand (SDL3) |
| `src/rt/net.c`, `lan.c`, `mpmenu.c` | Online play, finding games on the network, the Multiplayer menu |
| `src/rt/main.c` | Window, keyboard, timing, settings |

## Testing

`avsp.exe --headless N` runs N frames with no window and no sound device.

- `--shots DIR K` saves every Kth frame, `--wav FILE` saves the audio.
- `--press frame:port:mask[:hold]` scripts inputs; `tools/playscript.py` makes random sessions.
- `tools/iterate.sh N ...` regenerates and rebuilds if the game reaches untranslated code (`seeds.txt`).
- `tools/cmpframes.py out oracle/snap` compares frames with reference screenshots.

## State

- The game runs: boot, attract mode, coin, character select, stages and bosses (up to the Alien Queen seen), continue, game over, high scores.
- Picture: sampled attract-mode frames are pixel-identical to the MAME 0.289 reference.
- Sound: the mixer fed MAME's own sound commands matches MAME's output (0.97-0.98 correlation); the full port's frequency spectrum matches MAME within 0.1 dB; sound commands land within about 5 ms of MAME's.
- Hidden scripted sessions (1, 2 and 3 players, about 600,000 frames) reached no untranslated code.
- Speed: about 20-40 times faster than needed on the development PC.
- Online: 3-player games tested with three copies on one PC, staying identical; Host and Join dialogs tested, including finding a game over Radmin VPN.

## Credits

CPS2 encryption was broken by Andreas Naive; the cipher tables come from Nicola Salmoria's and
Charles MacDonald's work. Hardware behaviour was checked against the MAME project's CPS2 and QSound
documentation and source (QSound DSP analysis by superctr and Valley Bell).
