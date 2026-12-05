# Alien vs. Predator - PC native.   mingw32-make -j16
# src/gen is the game's own code, recompiled from the arcade ROM by tools/recomp68k.py;
# src/rt is the PC runtime that replaces the CPS2 board.
CC = gcc
B  = build
CFLAGS_GEN = -std=gnu11 -O1 -g0 -fwrapv -fno-strict-aliasing -w -Isrc/rt
CFLAGS_RT  = -IC:/msys64/mingw64/include -std=gnu11 -O2 -g -Wall -Wno-unused-function -fwrapv -fno-strict-aliasing -Isrc/rt
GEN = $(wildcard src/gen/*.c)
RT  = $(wildcard src/rt/*.c)
OBJS = $(patsubst src/%.c,$(B)/%.o,$(GEN) $(RT))

all: avsp.exe
avsp.exe: $(OBJS) $(B)/res.o
	$(CC) -o $@ $^ -static -mwindows C:/msys64/mingw64/lib/libSDL3.a C:/msys64/mingw64/lib/libz.a -lwinmm -lgdi32 -lhid -lsetupapi -lopengl32 -lws2_32 -liphlpapi -limm32 -lole32 -loleaut32 -lversion -luuid -ladvapi32 -lshell32 -ldinput8 -lcfgmgr32 -lm
$(B)/gen/%.o: src/gen/%.c src/rt/m68k.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_GEN) -c $< -o $@
$(B)/rt/%.o: src/rt/%.c $(wildcard src/rt/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_RT) -c $< -o $@
gen:
	python tools/recomp68k.py roms/prog_code.bin roms/prog_data.bin src/gen --seeds seeds.txt
	python tools/recompz80.py roms/z80.bin src/gen/z80prog.c
.PHONY: all gen

$(B)/res.o: res/avsp.rc res/avsp.ico res/resource.h
	@mkdir -p $(B)
	windres -I res res/avsp.rc -o $@
