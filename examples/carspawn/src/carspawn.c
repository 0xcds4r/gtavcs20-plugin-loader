#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "vcsplugin.h"

#define DEFAULT_KEY 0x76 /* VK_F7 */
#define DEFAULT_MODEL 270 /* Infernus */

static VCSPluginFiles g_files;
static uintptr_t g_camera_addr;
static int g_key = DEFAULT_KEY;
static int g_model = DEFAULT_MODEL;
static volatile LONG g_last_spawn_tick;

static int resolve_camera(uintptr_t base)
{
    static const char *SIG_RADIUS =
        "40 55 57 48 81 EC F8 00 00 00 48 8D 6C 24 30 "
        "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? F3 0F 10 05";
    uintptr_t radius = 0;
    if (!vcs_find_pattern_image(base, SIG_RADIUS, &radius)) return 0;
    if (!vcs_check_pattern(radius + 0x1B, "48 8D 0D ?? ?? ?? ??")) return 0;
    g_camera_addr = vcs_rip_target(radius + 0x1B, 7, vcs_read_i32(radius + 0x1E));
    return g_camera_addr && vcs_memory_readable(g_camera_addr + 0x38, 4);
}

static void spawn_car(void)
{
    LONG now = (LONG)GetTickCount();
    LONG last = InterlockedCompareExchange(&g_last_spawn_tick, now, 0);
    if (last && (ULONG)(now - last) < 300u) return;

    if (!g_camera_addr) {
        vcs_plugin_log(g_files.log_path, "spawn failed: camera=0");
        return;
    }

    float x = *(volatile float *)(g_camera_addr + 0x30);
    float y = *(volatile float *)(g_camera_addr + 0x34);
    float z = *(volatile float *)(g_camera_addr + 0x38) - 1.0f;
    int model = g_model;
    uint32_t car = 0;
    int ok = vcs_script_command(&scm_request_model, model);
    ok &= vcs_script_command(&scm_load_all_models_now);
    ok &= vcs_script_command(&scm_create_car, model, (double)x, (double)y, (double)z, &car);
    ok &= vcs_script_command(&scm_mark_model_as_no_longer_needed, model);
    vcs_plugin_log(g_files.log_path, "spawn queued ok=%d model=%d at %.1f %.1f %.1f", ok, model, x, y, z);
}

static DWORD WINAPI key_thread(LPVOID arg)
{
    (void)arg;
    int was_down = 0;
    for (;;) {
        int down = (GetAsyncKeyState(g_key) & 0x8000) != 0;
        if (down && !was_down) spawn_car();
        was_down = down;
        Sleep(30);
    }
    return 0;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 2) return;
    if (!vcs_plugin_files_init(&g_files, (const void *)&VCSPLUGIN_Init, "carspawn")) return;
    g_key = vcs_cfg_get_int(g_files.cfg_path, "CarSpawn", "key", DEFAULT_KEY, 1, 254);
    g_model = vcs_cfg_get_int(g_files.cfg_path, "CarSpawn", "model", DEFAULT_MODEL, 170, 281);
    if (!vcs_script_init(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "vcs_script_init failed");
        return;
    }
    if (!resolve_camera(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "camera signature resolve failed");
        return;
    }
    vcs_plugin_log(g_files.log_path, "init ok key=0x%02x model=%d space=%p camera=%llx",
                   (unsigned)g_key, g_model, (void *)vcs_script_space(),
                   (unsigned long long)g_camera_addr);
    HANDLE th = CreateThread(NULL, 0, key_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
