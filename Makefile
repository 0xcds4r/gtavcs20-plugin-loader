CC := x86_64-w64-mingw32-gcc
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20

CFLAGS := -O2 -Wall -Wextra -shared
LDFLAGS := -Wl,--kill-at -static-libgcc -Iinclude

all: libmpg123-0.dll

libmpg123-0.dll: src/dllmain.c src/libmpg123-0.def include/vcsplugin.h include/vcsmemory.h include/vcsplugin_util.h include/vcsscripting.h
	$(CC) $(CFLAGS) -o $@ src/dllmain.c src/libmpg123-0.def $(LDFLAGS)

sample: examples/sample_plugin.c include/vcsplugin.h
	$(CC) -O2 -Wall -Wextra -shared -Iinclude -o example_plugin.dll examples/sample_plugin.c -Wl,--kill-at -static-libgcc

modlist:
	$(MAKE) -C examples/modlist all

waterfx:
	$(MAKE) -C examples/waterfx all

affinity:
	$(MAKE) -C examples/affinity all

drawdistance:
	$(MAKE) -C examples/drawdistance all

carspawn:
	$(MAKE) -C examples/carspawn all

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	if [ ! -f "$(GAME_DIR)/libmpg123-0-orig.dll" ]; then \
		mv "$(GAME_DIR)/libmpg123-0.dll" "$(GAME_DIR)/libmpg123-0-orig.dll"; \
	fi
	cp libmpg123-0.dll "$(GAME_DIR)/libmpg123-0.dll"

clean:
	rm -f libmpg123-0.dll example_plugin.dll
	$(MAKE) -C examples/modlist clean
	$(MAKE) -C examples/waterfx clean
	$(MAKE) -C examples/affinity clean
	$(MAKE) -C examples/drawdistance clean
	$(MAKE) -C examples/carspawn clean

.PHONY: all sample modlist waterfx affinity drawdistance carspawn install clean
