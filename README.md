# gtavcs20-plugin-loader

English | [Русский](README-RU.md)

A simple DLL plugin loader for GTA Vice City Stories 20th Anniversary Edition.

It proxies `libmpg123-0.dll`: the original library is renamed to `libmpg123-0-orig.dll`, and every `mpg123_*` export is forwarded to it. This lets the loader run before the game code and load plugins from the `plugins` folder.

![Modlist plugin in the main menu](docs/screenshot.png)

## Install

1. Copy `libmpg123-0.dll` into the game folder (next to `gta_vcs.exe`).
2. Rename the original `libmpg123-0.dll` to `libmpg123-0-orig.dll` (if not done already).
3. Create a `plugins` folder in the game folder (the loader also creates it automatically).

Release archives and assets also include the original `libmpg123-0-orig.dll`.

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
- A plugin can optionally export `void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)`; it is called right after loading.
- Loader log: `plugins/loader.log`.

`VCSPLUGIN_Context` is defined in `include/vcsplugin.h`:

```c
typedef struct VCSPLUGIN_Context {
    uint32_t api_version;    /* struct/API version, currently 2 */
    uint32_t struct_size;
    uintptr_t base;          /* image base of gta_vcs.exe */
    size_t image_size;       /* PE SizeOfImage */
    HMODULE module;          /* HMODULE of gta_vcs.exe */
    uint32_t file_version_ms;/* PE file version MS (0 if no version resource) */
    uint32_t file_version_ls;/* PE file version LS (0 if no version resource) */
    uint64_t binary_hash;    /* FNV-1a 64 of gta_vcs.exe on disk */
    uint32_t mods_loaded;    /* plugins loaded successfully */
    uint32_t mods_total;     /* plugin DLLs found in plugins/ */
} VCSPLUGIN_Context;
```

Note: the current `gta_vcs.exe` has no PE version resource, so `file_version_*` are `0`.
Use `binary_hash` as the exact build identifier.

## Examples

- `examples/sample_plugin.c` — minimal plugin template.
- `examples/modlist/` — modlist overlay: shows loaded/total plugin count in the main/pause menu (`modlist.dll`, uses `make modlist` and copies to `plugins/`).
- `examples/waterfx/` — water shader plugin with an F8 settings menu (`waterfx.dll`, uses `make waterfx`).
- `examples/affinity/` — one-shot process/thread priority boost plus full CPU affinity mask check (`affinity.dll`, uses `make affinity`).
- `examples/drawdistance/` — raises far world draw distance/LOD and the main camera far clip (`drawdistance.dll`, uses `make drawdistance`).
- `examples/carspawn/` — test plugin for the scripting API: F7 toggles car spawn mode (spawns the selected model in front of the player), Q/E cycle models 170–279 (old car despawns, new one spawns) and a scripted subtitle shows `car model: <id>  (Q/E - switch)`; F7 again leaves the mode (`carspawn.dll`, uses `make carspawn`). Config: `plugins/carspawn.cfg` (`[CarSpawn] key=118 model=270`).

`include/vcsplugin.h` already includes `vcsmemory.h` and `vcsplugin_util.h`, so a plugin only needs one include. Shared helpers for plugin paths, logging and config reading live in `include/vcsplugin_util.h`:

- `vcs_plugin_files_init(&files, anchor, "myplugin")` fills `files.dir`, `files.log_path` and `files.cfg_path` using an address inside your plugin DLL.
- `vcs_plugin_log(files.log_path, fmt, ...)` appends a formatted line to the log.
- `vcs_cfg_get_string/int/float(...)` read values from INI-style configs.
- `vcs_cfg_read_file(...)` and `vcs_cfg_write_file(...)` read/write raw text configs.

## Scripting (SCM opcodes)

`include/vcsscripting.h` (included by `vcsplugin.h`) adds custom SCM opcode support. Call `vcs_script_init(ctx->base)` once in your plugin, then register handlers for unused opcodes (`0x0578`–`0x7FFF`; the engine handles `< 0x0578`):

```c
#include "vcsplugin.h"

static int my_opcode(VCSScript *script, uint16_t opcode, void *userdata)
{
    VCSScriptVar arg;
    if (!vcs_script_collect_params(script, 1, &arg))
        return VCS_SCRIPT_YIELD;
    vcs_plugin_log(g_files.log_path, "opcode 0x%04x arg=%d", opcode, arg.i32);
    return VCS_SCRIPT_CONTINUE;
}

/* VCSPLUGIN_Init: */
vcs_script_init(ctx->base);
vcs_script_register_opcode(0x0E00, my_opcode, NULL);
```

For quick calls use the variadic wrapper built on those definitions:

```c
uint32_t car = 0;
vcs_script_command(&scm_create_car, 270, (double)x, (double)y, (double)z, &car);
```

It encodes the command bytecode, queues it for the game thread and copies `v` arguments back after execution. Varargs mapping: `i` = `int`, `f` = `double` (promoted float), `s` = `const char *`, `v` = `uint32_t *` (value is read before execution and written back after). Commands with a variable-length `a` argument (`CALL`, `CALL_NOT`, `START_NEW_SCRIPT`) are not supported by this wrapper.

`vcsscripting.h` also declares all 1314 VCS SCM commands implemented in the executable as `static const VCSScriptCommand scm_<name> = { 0xXXXX, "args" };`. Signature characters: `v` = variable/handle operand or output slot, `i` = integer/bool/enum/model/label, `f` = float, `s` = string/GXT/zone key, `a` = variable-length argument list.

Handlers return `VCS_SCRIPT_CONTINUE` (0) to keep executing the script this frame or `VCS_SCRIPT_YIELD` (1) to stop until the next frame. Use `vcs_script_collect_params` / `vcs_script_store_params` for SCM operands, `vcs_script_get_var_ptr` for a single destination variable, `vcs_script_update_compare_flag` for condition results, `vcs_script_start_new(ip)` to start a script from an offset in `vcs_script_space()`, and `vcs_script_space_size()` (`300000` bytes in the current build).

Minimal plugin:

```c
#include <windows.h>
#include "../include/vcsplugin.h"

static const VCSPLUGIN_Context *g_ctx;

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    g_ctx = ctx;
    /* Use g_ctx->base + 0x... to call/write game memory. */
}
```

## Build

Requires `x86_64-w64-mingw32-gcc` (mingw-w64):

```sh
make all       # build libmpg123-0.dll loader
make sample    # build example_plugin.dll
make modlist   # build examples/modlist/modlist.dll
make waterfx   # build examples/waterfx/waterfx.dll
make affinity  # build examples/affinity/affinity.dll
make drawdistance # build examples/drawdistance/drawdistance.dll
make install   # install into GAME_DIR
```

`drawdistance.dll` is configured by `plugins/drawdistance.cfg` placed next to the DLL:

```ini
[DrawDistance]
scale=3.0
far_clip=3500.0
```

`scale` overrides the game's draw distance/LOD scale (vanilla menu range is 0.925–1.8, default 1.2), and `far_clip` sets the minimum far plane for the main camera. Logs go to `plugins/drawdistance.log`.


## Releases

Pushing a tag like `v1.0.0` triggers the GitHub Actions workflow, which builds the loader and plugins and attaches them to a GitHub Release.
