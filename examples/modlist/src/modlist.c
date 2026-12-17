#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "vcsplugin.h"
#include "vcsmemory.h"
#include "vcsplugin_util.h"

#define MODS_TEXT_SCALE 0.72f

typedef void (__cdecl *PrintStringFn)(float x, float y, const wchar_t *str, unsigned char flag);
typedef void (__cdecl *SetColorFn)(uint32_t color);
typedef void (__cdecl *SetScaleFn)(float x, float y);

static const VCSPLUGIN_Context *g_ctx;
static PrintStringFn g_orig_print;
static SetColorFn g_set_color;
static SetScaleFn g_set_scale;
static uintptr_t g_font_color;
static uintptr_t g_font_scale_x;
static uintptr_t g_font_scale_y;
static uintptr_t g_menu_ret;
static ULONGLONG g_last_draw;
static VCSPluginFiles g_files;

static const char *SIG_PRINTSTRING =
    "44 88 4C 24 20 4C 89 44 24 18 F3 0F 11 4C 24 10 "
    "F3 0F 11 44 24 08 55 57 48 81 EC 98 02 00 00";
static const char *SIG_SETCOLOR =
    "89 4C 24 08 55 57 48 81 EC E8 00 00 00 48 8D 6C 24 20 "
    "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 95 E0 00 00 00 "
    "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? F3 0F 10 05 ?? ?? ?? ?? 0F 2F 05";
static const char *SIG_SETSCALE =
    "F3 0F 11 4C 24 10 F3 0F 11 44 24 08 55 57 48 81 EC E8 00 00 00 "
    "48 8D 6C 24 20 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "F3 0F 10 85 E0 00 00 00 F3 0F 11 05 ?? ?? ?? ?? "
    "F3 0F 10 85 E8 00 00 00 F3 0F 11 05";
static const char *SIG_MENU_CALL =
    "45 33 C9 4C 8B 85 28 02 00 00 0F 28 C8 F3 0F 10 85 84 0F 00 00 "
    "E8 ?? ?? ?? ?? 48 83 BD 08 02 00 00 00 0F 84";
static const char *SIG_PRINT_PROLOGUE =
    "44 88 4C 24 20 4C 89 44 24 18 F3 0F 11 4C 24 10 F3 0F 11 44 24 08";

static wchar_t *append_uint(wchar_t *p, uint32_t v)
{
    wchar_t tmp[16];
    int n = 0;
    if (v == 0) {
        tmp[n++] = L'0';
    } else {
        while (v > 0) {
            tmp[n++] = (wchar_t)(L'0' + (v % 10));
            v /= 10;
        }
    }
    while (n > 0)
        *p++ = tmp[--n];
    return p;
}

static void build_text(wchar_t *buf, uint32_t loaded, uint32_t total)
{
    static const wchar_t prefix[] = L"Mods: ";
    wchar_t *p = buf;
    for (const wchar_t *s = prefix; *s; s++)
        *p++ = *s;
    p = append_uint(p, loaded);
    *p++ = L' ';
    *p++ = L'/';
    *p++ = L' ';
    p = append_uint(p, total);
    *p = L'\0';
}

static void hook_print(float x, float y, const wchar_t *str, unsigned char flag)
{
    g_orig_print(x, y, str, flag);

    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    if (ret == g_menu_ret) {
        ULONGLONG now = GetTickCount64();
        if (now - g_last_draw >= 2) {
            g_last_draw = now;
            wchar_t buf[48];
            build_text(buf, g_ctx->mods_loaded, g_ctx->mods_total);
            uint32_t old_color = *(volatile uint32_t *)g_font_color;
            float old_scale_x = *(volatile float *)g_font_scale_x;
            float old_scale_y = *(volatile float *)g_font_scale_y;
            g_set_color(0xFF00FFFFu);
            g_set_scale(old_scale_x * MODS_TEXT_SCALE, old_scale_y * MODS_TEXT_SCALE);
            g_orig_print(130.0f, 1030.0f, buf, flag);
            g_set_scale(old_scale_x, old_scale_y);
            g_set_color(old_color);
        }
    }
}

static int resolve_addresses(uintptr_t base, uintptr_t *print_fn, uintptr_t *set_color_fn,
                             uintptr_t *set_scale_fn)
{
    uintptr_t colors[8], scales[8];
    size_t ncolors = vcs_find_pattern_image_all(base, SIG_SETCOLOR, colors, 8);
    size_t nscales = vcs_find_pattern_image_all(base, SIG_SETSCALE, scales, 8);
    uintptr_t color = 0, sx = 0, sy = 0, set_color = 0, set_scale = 0;
    for (size_t i = 0; i < ncolors && !color; i++) {
        uintptr_t m = 0;
        if (!vcs_find_pattern_in_range(colors[i], colors[i] + 0x80,
                "48 8D 95 E0 00 00 00 48 8D 0D ?? ?? ?? ??", &m))
            continue;
        uintptr_t c = vcs_rip_target(m + 7, 7, vcs_read_i32(m + 10));
        for (size_t j = 0; j < nscales; j++) {
            uintptr_t st[2] = {0, 0};
            if (vcs_find_pattern_all_in_range(scales[j], scales[j] + 0x80,
                    "F3 0F 11 05 ?? ?? ?? ??", st, 2) < 2)
                continue;
            uintptr_t x = vcs_resolve_rip32(st[0], 8, 4);
            uintptr_t y = vcs_resolve_rip32(st[1], 8, 4);
            if (c && x == c + 4 && y == c + 8) {
                color = c;
                sx = x;
                sy = y;
                set_color = colors[i];
                set_scale = scales[j];
                break;
            }
        }
    }
    if (!color)
        return 0;
    uintptr_t print_addr = 0, menu_match = 0;
    if (!vcs_find_pattern_image(base, SIG_PRINTSTRING, &print_addr))
        return 0;
    if (!vcs_find_pattern_image(base, SIG_MENU_CALL, &menu_match))
        return 0;
    g_font_color = color;
    g_font_scale_x = sx;
    g_font_scale_y = sy;
    g_menu_ret = menu_match + 0x1a;
    *print_fn = print_addr;
    *set_color_fn = set_color;
    *set_scale_fn = set_scale;
    return 1;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    g_ctx = ctx;
    if (!ctx || ctx->api_version < 2)
        return;
    if (!vcs_plugin_files_init(&g_files, (const void *)&VCSPLUGIN_Init, "modlist"))
        return;
    uintptr_t print_fn = 0, set_color = 0, set_scale = 0;
    if (!resolve_addresses(ctx->base, &print_fn, &set_color, &set_scale)) {
        vcs_plugin_log(g_files.log_path, "modlist address resolve failed");
        return;
    }
    g_set_color = (SetColorFn)set_color;
    g_set_scale = (SetScaleFn)set_scale;
    void *tramp = NULL;
    if (vcs_install_hook(ctx->base, print_fn, SIG_PRINT_PROLOGUE, (void *)&hook_print, &tramp)) {
        g_orig_print = (PrintStringFn)tramp;
        vcs_plugin_log(g_files.log_path, "modlist init ok loaded=%u total=%u",
                       (unsigned)ctx->mods_loaded, (unsigned)ctx->mods_total);
    } else {
        vcs_plugin_log(g_files.log_path, "modlist print hook install failed");
    }
}
