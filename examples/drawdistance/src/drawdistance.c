#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vcsplugin.h"
#include "vcsmemory.h"

typedef void (__fastcall *SetFarPlaneFn)(void *cam, float far_plane);

static uintptr_t g_lod_scale_addr;
static uintptr_t g_main_camera_addr;
static SetFarPlaneFn g_orig_set_far_plane;
static float g_scale = 3.0f;
static float g_far_clip = 3500.0f;
static char g_log_path[MAX_PATH];
static volatile LONG g_far_logs;

static const char *SIG_LOD_WRITE =
    "48 8B 85 20 01 00 00 F3 0F 10 40 28 F3 0F 11 05 ?? ?? ?? ??";
static const char *SIG_MAIN_CAMERA =
    "48 83 3D ?? ?? ?? ?? 00 75 07 32 C0 E9 ?? ?? ?? ?? "
    "F3 0F 10 0D ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? E8";
static const char *SIG_SETFAR_BODY =
    "F3 0F 11 40 4C 48 8B 8D E0 00 00 00 E8 ?? ?? ?? ?? "
    "48 8B 8D E0 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 74 14";
static const char *SIG_SETFAR_PROLOGUE =
    "F3 0F 11 4C 24 10 48 89 4C 24 08 55 57 48 81 EC E8 00 00 00";

static void logline(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        DWORD w;
        WriteFile(h, buf, (DWORD)n, &w, NULL);
        CloseHandle(h);
    }
}

static int is_main_camera(const void *cam)
{
    if (!g_main_camera_addr) return 1;
    uintptr_t main_cam = vcs_read_u64(g_main_camera_addr);
    if (!main_cam) return 0;
    return cam == (const void *)main_cam;
}

static void __fastcall hook_set_far_plane(void *cam, float far_plane)
{
    float use_far = far_plane;
    if (g_far_clip > 0.0f && is_main_camera(cam)) {
        if (use_far < g_far_clip) use_far = g_far_clip;
        if (InterlockedIncrement(&g_far_logs) <= 8) {
            logline("setFarPlane cam=%p orig=%.1f -> %.1f", cam, far_plane, use_far);
        }
    }
    if (g_orig_set_far_plane) g_orig_set_far_plane(cam, use_far);
}

static DWORD WINAPI scale_worker(LPVOID arg)
{
    (void)arg;
    float last = 0.0f;
    int changes = 0;
    for (;;) {
        if (g_lod_scale_addr) {
            float cur = *(volatile float *)g_lod_scale_addr;
            if (cur != g_scale) {
                if (cur != last && changes < 8) {
                    logline("lod scale %.4f -> %.4f", cur, g_scale);
                    changes++;
                    last = cur;
                }
                *(volatile float *)g_lod_scale_addr = g_scale;
            }
        }
        Sleep(100);
    }
    return 0;
}

static void read_config(const char *cfg_path)
{
    char buf[64];
    GetPrivateProfileStringA("DrawDistance", "scale", "3.0", buf, sizeof(buf), cfg_path);
    float s = (float)atof(buf);
    if (s > 0.1f && s <= 20.0f) g_scale = s;
    GetPrivateProfileStringA("DrawDistance", "far_clip", "3500.0", buf, sizeof(buf), cfg_path);
    float f = (float)atof(buf);
    if (f >= 100.0f && f <= 50000.0f) g_far_clip = f;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 2) return;
    char plugin_dir[MAX_PATH] = {0};
    HMODULE hm = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&VCSPLUGIN_Init, &hm);
    GetModuleFileNameA(hm, plugin_dir, MAX_PATH);
    char *slash = strrchr(plugin_dir, '\\');
    if (slash) *slash = 0;
    snprintf(g_log_path, sizeof(g_log_path), "%s\\drawdistance.log", plugin_dir);
    char cfg_path[MAX_PATH];
    snprintf(cfg_path, sizeof(cfg_path), "%s\\drawdistance.cfg", plugin_dir);
    read_config(cfg_path);

    uintptr_t lod_match = 0, cam_match = 0, far_match = 0;
    if (!vcs_find_pattern_image(ctx->base, SIG_LOD_WRITE, &lod_match)) {
        logline("lod scale signature not found");
        return;
    }
    g_lod_scale_addr = vcs_resolve_rip32(lod_match + 12, 8, 4);
    if (!g_lod_scale_addr || !vcs_memory_readable(g_lod_scale_addr, 4)) {
        logline("lod scale address invalid: %llx", (unsigned long long)g_lod_scale_addr);
        return;
    }
    if (!vcs_find_pattern_image(ctx->base, SIG_MAIN_CAMERA, &cam_match)) {
        logline("main camera signature not found");
        return;
    }
    g_main_camera_addr = vcs_resolve_rip32(cam_match + 25, 7, 3);
    if (!g_main_camera_addr || !vcs_memory_readable(g_main_camera_addr, 8)) {
        logline("main camera address invalid: %llx", (unsigned long long)g_main_camera_addr);
        return;
    }
    if (!vcs_find_pattern_image(ctx->base, SIG_SETFAR_BODY, &far_match)) {
        logline("setfar signature not found");
        return;
    }
    uintptr_t far_fn = vcs_find_function_start(ctx->base, far_match);
    if (!far_fn) {
        logline("setfar function start not found");
        return;
    }
    void *tramp = NULL;
    if (!vcs_install_hook(ctx->base, far_fn, SIG_SETFAR_PROLOGUE, (void *)&hook_set_far_plane, &tramp)) {
        logline("setfar hook install failed at %llx", (unsigned long long)far_fn);
        return;
    }
    g_orig_set_far_plane = (SetFarPlaneFn)tramp;
    float initial_lod = *(volatile float *)g_lod_scale_addr;
    *(volatile float *)g_lod_scale_addr = g_scale;
    logline("drawdistance init scale=%.2f far_clip=%.1f lod=%.4f->%.2f lod_addr=%llx cam_addr=%llx setfar=%llx tramp=%p",
            g_scale, g_far_clip, initial_lod, g_scale,
            (unsigned long long)g_lod_scale_addr, (unsigned long long)g_main_camera_addr,
            (unsigned long long)far_fn, tramp);
    HANDLE th = CreateThread(NULL, 0, scale_worker, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
