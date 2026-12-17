CC := x86_64-w64-mingw32-gcc
CXX := x86_64-w64-mingw32-g++
GAME_DIR ?= $(HOME)/.wine/drive_c/Games/GTAVCS20
IMGUI_DIR := third_party/imgui
IMGUI_SRC := $(IMGUI_DIR)/imgui.cpp $(IMGUI_DIR)/imgui_draw.cpp $(IMGUI_DIR)/imgui_tables.cpp $(IMGUI_DIR)/imgui_widgets.cpp \
	$(IMGUI_DIR)/backends/imgui_impl_dx9.cpp $(IMGUI_DIR)/backends/imgui_impl_win32.cpp
IMGUI_OBJ := $(patsubst %.cpp,build/%.o,$(IMGUI_SRC))
CFLAGS := -O2 -Wall -Wextra -I$(IMGUI_DIR) -I$(IMGUI_DIR)/backends
CXXFLAGS := -O2 -std=c++17 -I$(IMGUI_DIR) -I$(IMGUI_DIR)/backends -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD

all: waterfx.dll

build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/waterfx.o: src/waterfx.c src/water_shaders.h ../../include/vcsscripting.h ../../include/vcsplugin.h ../../include/vcsmemory.h ../../include/vcsplugin_util.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -c $< -o $@
build/ui.o: src/ui.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

waterfx.dll: build/waterfx.o build/ui.o $(IMGUI_OBJ)
	$(CXX) -shared -o $@ build/waterfx.o build/ui.o $(IMGUI_OBJ) -Wl,--kill-at -static -ld3d9 -lgdi32 -luser32 -limm32 -ldwmapi

install: all
	mkdir -p "$(GAME_DIR)/plugins"
	cp waterfx.dll "$(GAME_DIR)/plugins/waterfx.dll"

clean:
	rm -rf build waterfx.dll
.PHONY: all install clean
