# gtavcs20-plugin-loader

[English](README.md) | Русский

Простой загрузчик DLL-плагинов для GTA Vice City Stories 20th Anniversary Edition.

Он подменяет `libmpg123-0.dll`: оригинальная библиотека переименовывается в `libmpg123-0-orig.dll`, а все экспорты `mpg123_*` перенаправляются на неё. Благодаря этому загрузчик запускается до кода игры и подгружает плагины из папки `plugins`.

![Плагин modlist в главном меню](docs/screenshot.png)

## Установка

1. Скопируйте `libmpg123-0.dll` в папку игры (рядом с `gta_vcs.exe`).
2. Переименуйте оригинальную `libmpg123-0.dll` в `libmpg123-0-orig.dll` (если ещё не сделано).
3. Создайте папку `plugins` в папке игры (загрузчик также создаёт её автоматически).

В релизном архиве и ассетах также лежит оригинальная `libmpg123-0-orig.dll`.

После первого запуска структура выглядит так:

```
GTAVCS20/
  gta_vcs.exe
  libmpg123-0.dll          <- загрузчик (из этого репозитория)
  libmpg123-0-orig.dll     <- оригинальная mpg123
  plugins/
    my_plugin.dll
```

Либо выполните `make install` с `GAME_DIR=/путь/к/папке/игры`.

## Плагины

- Плагинами считаются только x64 `*.dll` из `plugins/`, экспортирующие `VCSPLUGIN_Init`; остальные DLL пропускаются и пишутся в лог.
- Плагины загружаются в алфавитном порядке через `LoadLibraryA`, затем вызывается `int VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)`. Верните `1` при успехе и `0` при ошибке (такой плагин не считается загруженным).
- Загрузка выполняется в рабочем потоке вне `DllMain`/loader lock.
- Фатальное исключение в `VCSPLUGIN_Init` перехватывается, пишется в лог с базой/смещением плагина, после чего загрузчик продолжает загрузку остальных плагинов.
- Лог загрузчика: `plugins/loader.log` (с временем, очищается при старте, содержит базу и размер каждого плагина).

`VCSPLUGIN_Context` описан в `include/vcsplugin.h`:

```c
typedef struct VCSPLUGIN_Context {
    uint32_t api_version;    /* версия API/структуры, сейчас 3 */
    uint32_t struct_size;
    uintptr_t base;          /* база образа gta_vcs.exe */
    size_t image_size;       /* PE SizeOfImage */
    HMODULE module;          /* HMODULE от gta_vcs.exe */
    uint32_t file_version_ms;/* PE-версия файла MS (0, если ресурс версии отсутствует) */
    uint32_t file_version_ls;/* PE-версия файла LS (0, если ресурс версии отсутствует) */
    uint64_t binary_hash;    /* FNV-1a 64 от gta_vcs.exe на диске */
    uint32_t mods_loaded;    /* успешно загруженные плагины */
    uint32_t mods_total;     /* валидные DLL-плагины, найденные в plugins/ */
} VCSPLUGIN_Context;
```

Примечание: у текущего `gta_vcs.exe` нет PE-ресурса версии, поэтому `file_version_*` равны `0`.
Для точной идентификации сборки используйте `binary_hash`.

## Примеры

- `examples/sample_plugin.c` — минимальный шаблон плагина.
- `examples/modlist/` — оверлей со списком модов: показывает количество загруженных из общего числа плагинов в главном меню и паузе (`modlist.dll`, собирается через `make modlist` и копируется в `plugins/`).
- `examples/waterfx/` — плагин шейдера воды с меню настроек по F8 (`waterfx.dll`, собирается через `make waterfx`).
- `examples/carspawn/` — тестовый плагин для scripting API: F7 включает/выключает режим спауна машины (спаунит выбранную модель перед игроком), Q/E переключают модели 170–279 (старая машина деспаунится, новая появляется), субтитр показывает `car model: <id>  (Q/E - switch)`; повторное F7 выходит из режима (`carspawn.dll`, собирается через `make carspawn`). Конфиг: `plugins/carspawn.cfg` (`[CarSpawn] key=118 model=270`).

`include/vcsplugin.h` уже подключает `vcsmemory.h` и `vcsplugin_util.h`, поэтому плагину достаточно одного include. Общие хелперы для путей, логов и чтения конфигов лежат в `include/vcsplugin_util.h`:

- `vcs_plugin_files_init(&files, anchor, "myplugin")` заполняет `files.dir`, `files.log_path` и `files.cfg_path`, вычисляя папку по адресу внутри DLL плагина.
- `vcs_plugin_log(files.log_path, fmt, ...)` дописывает форматированную строку в лог.
- `vcs_cfg_get_string/int/float(...)` читают значения из INI-конфигов.
- `vcs_cfg_read_file(...)` и `vcs_cfg_write_file(...)` читают/пишут сырые текстовые конфиги.

## Скриптинг (SCM-опкоды)

`include/vcsscripting.h` (подключается через `vcsplugin.h`) добавляет поддержку пользовательских SCM-опкодов. Вызовите `vcs_script_init(ctx->base)` один раз в плагине, затем регистрируйте обработчики для свободных опкодов (`0x0578`–`0x7FFF`; движок обрабатывает `< 0x0578`):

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

Для быстрого вызова есть variadic-обёртка поверх этих определений:

```c
uint32_t car = 0;
vcs_script_command(&scm_create_car, 270, (double)x, (double)y, (double)z, &car);
```

Она кодирует байткод команды, ставит его в очередь на игровой поток и копирует `v`-аргументы обратно после выполнения. Соответствие varargs: `i` = `int`, `f` = `double` (float повышается), `s` = `const char *`, `v` = `uint32_t *` (значение читается до выполнения и записывается обратно после). Команды с `a` (список аргументов переменной длины: `CALL`, `CALL_NOT`, `START_NEW_SCRIPT`) через эту обёртку не поддерживаются.

В `vcsscripting.h` также объявлены все 1314 SCM-команд VCS, реализованных в исполняемом файле, в виде `static const VCSScriptCommand scm_<name> = { 0xXXXX, "args" };`. Обозначения аргументов: `v` — переменная/хендл или выходной слот, `i` — целое/bool/enum/модель/метка, `f` — float, `s` — строка/GXT/зона, `a` — список аргументов переменной длины.

Обработчик возвращает `VCS_SCRIPT_CONTINUE` (0), чтобы продолжить выполнение скрипта в этом кадре, или `VCS_SCRIPT_YIELD` (1), чтобы остановить его до следующего кадра. Для операндов SCM используйте `vcs_script_collect_params` / `vcs_script_store_params`, для одной переменной-приёмника — `vcs_script_get_var_ptr`, для результата условия — `vcs_script_update_compare_flag`, для запуска скрипта со смещения в `vcs_script_space()` — `vcs_script_start_new(ip)`, размер пространства — `vcs_script_space_size()` (`300000` байт в текущей сборке).

Минимальный плагин:

```c
#include <windows.h>
#include "../include/vcsplugin.h"

static const VCSPLUGIN_Context *g_ctx;

__declspec(dllexport) int VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 3) return 0;
    g_ctx = ctx;
    /* Используйте g_ctx->base + 0x... для вызова/записи памяти игры. */
    return 1;
}
```

## Сборка

Требуется `x86_64-w64-mingw32-gcc` (mingw-w64):

```sh
make all       # собрать загрузчик libmpg123-0.dll
make sample    # собрать example_plugin.dll
make modlist   # собрать examples/modlist/modlist.dll
make waterfx   # собрать examples/waterfx/waterfx.dll
make install   # установить в GAME_DIR
```

## Релизы

Пуш тега вида `v1.0.0` запускает GitHub Actions workflow, который собирает загрузчик, `modlist.dll` и `carspawn.dll` и прикладывает их к GitHub Release. Примеры `example_plugin`, `waterfx` и `drawdistance` остаются в `examples/` и в релиз не входят.
