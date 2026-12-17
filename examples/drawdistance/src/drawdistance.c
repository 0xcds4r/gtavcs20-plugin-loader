#include <windows.h>
#include <stdint.h>
#include "vcsplugin.h"
#include "vcsmemory.h"
#include "vcsplugin_util.h"

typedef void (__fastcall *SetFarPlaneFn)(void *cam, float far_plane);

static uintptr_t g_lod_scale_addr;
static uintptr_t g_main_camera_addr;
static SetFarPlaneFn g_orig_set_far_plane;
static float g_scale = 3.0f;
static float g_far_clip = 3500.0f;
static VCSPluginFiles g_files;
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
            vcs_plugin_log(g_files.log_path, "setFarPlane cam=%p orig=%.1f -> %.1f", cam, far_plane, use_far);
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
                    vcs_plugin_log(g_files.log_path, "lod scale %.4f -> %.4f", cur, g_scale);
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

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 2) return;
    if (!vcs_plugin_files_init(&g_files, (const void *)&VCSPLUGIN_Init, "drawdistance")) return;
    g_scale = vcs_cfg_get_float(g_files.cfg_path, "DrawDistance", "scale", 3.0f, 0.1f, 20.0f);
    g_far_clip = vcs_cfg_get_float(g_files.cfg_path, "DrawDistance", "far_clip", 3500.0f, 100.0f, 50000.0f);

    uintptr_t lod_match = 0, cam_match = 0, far_match = 0;
    if (!vcs_find_pattern_image(ctx->base, SIG_LOD_WRITE, &lod_match)) {
        vcs_plugin_log(g_files.log_path, "lod scale signature not found");
        return;
    }
    g_lod_scale_addr = vcs_resolve_rip32(lod_match + 12, 8, 4);
    if (!g_lod_scale_addr || !vcs_memory_readable(g_lod_scale_addr, 4)) {
        vcs_plugin_log(g_files.log_path, "lod scale address invalid: %llx", (unsigned long long)g_lod_scale_addr);
        return;
    }
    if (!vcs_find_pattern_image(ctx->base, SIG_MAIN_CAMERA, &cam_match)) {
        vcs_plugin_log(g_files.log_path, "main camera signature not found");
        return;
    }
    g_main_camera_addr = vcs_resolve_rip32(cam_match + 25, 7, 3);
    if (!g_main_camera_addr || !vcs_memory_readable(g_main_camera_addr, 8)) {
        vcs_plugin_log(g_files.log_path, "main camera address invalid: %llx", (unsigned long long)g_main_camera_addr);
        return;
    }
    if (!vcs_find_pattern_image(ctx->base, SIG_SETFAR_BODY, &far_match)) {
        vcs_plugin_log(g_files.log_path, "setfar signature not found");
        return;
    }
    uintptr_t far_fn = vcs_find_function_start(ctx->base, far_match);
    if (!far_fn) {
        vcs_plugin_log(g_files.log_path, "setfar function start not found");
        return;
    }
    void *tramp = NULL;
    if (!vcs_install_hook(ctx->base, far_fn, SIG_SETFAR_PROLOGUE, (void *)&hook_set_far_plane, &tramp)) {
        vcs_plugin_log(g_files.log_path, "setfar hook install failed at %llx", (unsigned long long)far_fn);
        return;
    }
    g_orig_set_far_plane = (SetFarPlaneFn)tramp;
    float initial_lod = *(volatile float *)g_lod_scale_addr;
    *(volatile float *)g_lod_scale_addr = g_scale;
    vcs_plugin_log(g_files.log_path, "drawdistance init scale=%.2f far_clip=%.1f lod=%.4f->%.2f lod_addr=%llx cam_addr=%llx setfar=%llx tramp=%p",
            g_scale, g_far_clip, initial_lod, g_scale,
            (unsigned long long)g_lod_scale_addr, (unsigned long long)g_main_camera_addr,
            (unsigned long long)far_fn, tramp);
    HANDLE th = CreateThread(NULL, 0, scale_worker, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
