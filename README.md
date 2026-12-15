# gtavcs20-plugin-loader

A simple DLL plugin loader for GTA Vice City Stories 20th Anniversary Edition.

It proxies `libmpg123-0.dll`: the original library is renamed to `libmpg123-0-orig.dll`, and every `mpg123_*` export is forwarded to it. This lets the loader run before the game code and load plugins from the `plugins` folder.

## Install

1. Copy `libmpg123-0.dll` into the game folder (next to `gta_vcs.exe`).
2. Rename the original `libmpg123-0.dll` to `libmpg123-0-orig.dll` (if not done already).
3. Create a `plugins` folder in the game folder (the loader also creates it automatically).

On the first launch the folder looks like this:

```
GTAVCS20/
  gta_vcs.exe
  libmpg123-0.dll          <- loader (from this repo)
  libmpg123-0-orig.dll     <- original mpg123
  plugins/
    my_plugin.dll
```

Or run `make install` with `GAME_DIR=/path/to/game/folder`.

## Plugins

- Any x64 `*.dll` in `plugins/` is loaded with `LoadLibraryA` at startup.
- A plugin can optionally export `void VCSPLUGIN_Init(void)`; it is called right after loading.
- Loader log: `plugins/loader.log`.

Minimal plugin:

```c
#include <windows.h>

__declspec(dllexport) void VCSPLUGIN_Init(void)
{
    /* setup hooks here */
}
```

## Build

Requires `x86_64-w64-mingw32-gcc` (mingw-w64):

```sh
make all       # build libmpg123-0.dll loader
make sample    # build example_plugin.dll
make install   # install into GAME_DIR
```

## Releases

Pushing a tag like `v1.0.0` triggers the GitHub Actions workflow, which builds the loader and example plugin and attaches them to a GitHub Release.
