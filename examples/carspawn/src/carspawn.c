#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "vcsplugin.h"

#define CARSPAWN_SCRIPT_OFFSET 0x48000u
#define DEFAULT_KEY 0x76 /* VK_F7 */
#define DEFAULT_MODEL 270 /* Infernus */

static VCSPluginFiles g_files;
static uintptr_t g_camera_addr;
static int g_key = DEFAULT_KEY;
static int g_model = DEFAULT_MODEL;
static volatile LONG g_last_spawn_tick;

static uint8_t *put_op(uint8_t *p, uint16_t op)
{
    p[0] = (uint8_t)(op & 0xFF);
    p[1] = (uint8_t)(op >> 8);
    return p + 2;
}

static uint8_t *put_u32(uint8_t *p, uint32_t v)
{
    *p++ = 0x06; /* immediate 32-bit operand */
    memcpy(p, &v, 4);
    return p + 4;
}

static uint8_t *put_float(uint8_t *p, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    return put_u32(p, v);
}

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

    uint8_t *space = vcs_script_space();
    if (!space || !g_camera_addr) {
        vcs_plugin_log(g_files.log_path, "spawn failed: space=%p camera=%llx", space,
                       (unsigned long long)g_camera_addr);
        return;
    }

    float x = *(volatile float *)(g_camera_addr + 0x30);
    float y = *(volatile float *)(g_camera_addr + 0x34);
    float z = *(volatile float *)(g_camera_addr + 0x38) - 1.0f;
    uint32_t model = (uint32_t)g_model;

    uint8_t *p = space + CARSPAWN_SCRIPT_OFFSET;
    p = put_op(p, 0x0160); p = put_u32(p, model); /* REQUEST_MODEL model */
    p = put_op(p, 0x0228);                         /* LOAD_ALL_MODELS_NOW */
    p = put_op(p, 0x0048);                         /* CREATE_CAR model, x, y, z, local0 */
    p = put_u32(p, model);
    p = put_float(p, x);
    p = put_float(p, y);
    p = put_float(p, z);
    *p++ = 0x0D;                                   /* local variable 0 output slot */
    p = put_op(p, 0x0162); p = put_u32(p, model); /* MARK_MODEL_AS_NO_LONGER_NEEDED */
    p = put_op(p, 0x0023);                         /* TERMINATE_THIS_SCRIPT */

    if (!vcs_script_start_new_deferred(CARSPAWN_SCRIPT_OFFSET)) {
        vcs_plugin_log(g_files.log_path, "deferred start failed");
        return;
    }
    vcs_plugin_log(g_files.log_path, "spawn queued model=%u at %.1f %.1f %.1f", model, x, y, z);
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
