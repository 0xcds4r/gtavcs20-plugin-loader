#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "vcsplugin.h"
#include "vcsmemory.h"

#define RVA_CFONT_PRINTSTRING 0x7e2710
#define RVA_MENU_ITEM_PRINT   0x6111e6
#define RVA_CFONT_SETCOLOR    0x7e66a0
#define RVA_CFONT_SETSCALE    0x7e6ad0
#define RVA_FONT_COLOR        0x237bb60
#define RVA_FONT_SCALE        0x237bb64
#define MODS_TEXT_SCALE       0.72f
#define EXPECTED_BINARY_HASH  0x4c051b2262126954ULL

typedef void (__cdecl *PrintStringFn)(float x, float y, const wchar_t *str, unsigned char flag);
typedef void (__cdecl *SetColorFn)(uint32_t color);
typedef void (__cdecl *SetScaleFn)(float x, float y);

static const VCSPLUGIN_Context *g_ctx;
static PrintStringFn g_orig_print;
static SetColorFn g_set_color;
static SetScaleFn g_set_scale;
static ULONGLONG g_last_draw;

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
    if (ret - g_ctx->base == RVA_MENU_ITEM_PRINT) {
        ULONGLONG now = GetTickCount64();
        if (now - g_last_draw >= 2) {
            g_last_draw = now;
            wchar_t buf[48];
            build_text(buf, g_ctx->mods_loaded, g_ctx->mods_total);
            uint32_t old_color = *(volatile uint32_t *)(g_ctx->base + RVA_FONT_COLOR);
            float old_scale_x = *(volatile float *)(g_ctx->base + RVA_FONT_SCALE);
            float old_scale_y = *(volatile float *)(g_ctx->base + RVA_FONT_SCALE + 4);
            g_set_color(0xFF00FFFFu);
            g_set_scale(old_scale_x * MODS_TEXT_SCALE, old_scale_y * MODS_TEXT_SCALE);
            g_orig_print(130.0f, 1030.0f, buf, flag);
            g_set_scale(old_scale_x, old_scale_y);
            g_set_color(old_color);
        }
    }
}

static int install_hook(uintptr_t target)
{
    static const unsigned char expected[22] = {
        0x44, 0x88, 0x4C, 0x24, 0x20,
        0x4C, 0x89, 0x44, 0x24, 0x18,
        0xF3, 0x0F, 0x11, 0x4C, 0x24, 0x10,
        0xF3, 0x0F, 0x11, 0x44, 0x24, 0x08
    };
    if (memcmp((const void *)target, expected, sizeof(expected)) != 0)
        return 0;

    void *tramp = NULL;
    for (int i = 1; i < 0x800 && !tramp; i++) {
        uintptr_t cand = (g_ctx->base - (uintptr_t)i * 0x100000) & ~0xffffULL;
        void *p = VirtualAlloc((void *)cand, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) {
            tramp = p;
            break;
        }
        cand = (g_ctx->base + (uintptr_t)i * 0x100000) & ~0xffffULL;
        p = VirtualAlloc((void *)cand, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) {
            tramp = p;
            break;
        }
    }
    if (!tramp)
        return 0;

    unsigned char *t = (unsigned char *)tramp;
    memcpy(t, (const void *)target, sizeof(expected));
    t[22] = 0xFF; t[23] = 0x25;
    *(uint32_t *)(t + 24) = 0;
    *(uint64_t *)(t + 28) = target + 22;
    g_orig_print = (PrintStringFn)tramp;

    unsigned char *relay = t + 0x40;
    relay[0] = 0xFF; relay[1] = 0x25;
    *(uint32_t *)(relay + 2) = 0;
    *(uint64_t *)(relay + 6) = (uintptr_t)&hook_print;

    DWORD old;
    if (!VirtualProtect((void *)target, 32, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    unsigned char *p = (unsigned char *)target;
    p[0] = 0xE9;
    *(int32_t *)(p + 1) = (int32_t)((uintptr_t)relay - (target + 5));
    VirtualProtect((void *)target, 32, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)target, 32);
    return 1;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    g_ctx = ctx;
    if (!ctx || ctx->api_version < 2)
        return;
    if (ctx->binary_hash != EXPECTED_BINARY_HASH)
        return;
    g_set_color = (SetColorFn)(ctx->base + RVA_CFONT_SETCOLOR);
    g_set_scale = (SetScaleFn)(ctx->base + RVA_CFONT_SETSCALE);
    install_hook(ctx->base + RVA_CFONT_PRINTSTRING);
}
