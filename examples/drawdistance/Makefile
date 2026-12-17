CC := x86_64-w64-mingw32-gcc
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20

all: drawdistance.dll

drawdistance.dll: src/drawdistance.c ../../include/vcsscripting.h ../../include/vcsplugin.h ../../include/vcsplugin_util.h ../../include/vcsmemory.h
	$(CC) -O2 -Wall -Wextra -shared -I../../include -o $@ src/drawdistance.c -Wl,--kill-at -static-libgcc

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	cp drawdistance.dll "$(GAME_DIR)/plugins/drawdistance.dll"

clean:
	rm -f drawdistance.dll

.PHONY: all install clean
