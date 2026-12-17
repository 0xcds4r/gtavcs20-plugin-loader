CC := x86_64-w64-mingw32-gcc
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20

all: carspawn.dll

carspawn.dll: src/carspawn.c ../../include/vcsplugin.h ../../include/vcsscripting.h
	$(CC) -O2 -Wall -Wextra -shared -I../../include -o $@ src/carspawn.c -Wl,--kill-at -static-libgcc -luser32

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	cp carspawn.dll "$(GAME_DIR)/plugins/carspawn.dll"

clean:
	rm -f carspawn.dll

.PHONY: all install clean
