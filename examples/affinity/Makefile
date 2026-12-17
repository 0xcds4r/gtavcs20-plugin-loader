CC := x86_64-w64-mingw32-gcc
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20

all: affinity.dll

affinity.dll: src/affinity.c ../../include/vcsscripting.h ../../include/vcsplugin.h ../../include/vcsplugin_util.h
	$(CC) -O2 -Wall -Wextra -shared -I../../include -o $@ src/affinity.c -Wl,--kill-at -static-libgcc

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	cp affinity.dll "$(GAME_DIR)/plugins/affinity.dll"

clean:
	rm -f affinity.dll

.PHONY: all install clean
