CC := x86_64-w64-mingw32-gcc
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20

all: modlist.dll

modlist.dll: src/modlist.c ../../include/vcsscripting.h ../../include/vcsplugin.h ../../include/vcsplugin_util.h ../../include/vcsmemory.h
	$(CC) -O2 -Wall -Wextra -shared -I../../include -o $@ src/modlist.c -Wl,--kill-at -static-libgcc

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	cp modlist.dll "$(GAME_DIR)/plugins/modlist.dll"

clean:
	rm -f modlist.dll

.PHONY: all install clean
