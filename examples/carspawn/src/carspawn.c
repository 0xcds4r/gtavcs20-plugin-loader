#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <wchar.h>
#include "vcsplugin.h"

#define DEFAULT_KEY 0x76 /* VK_F7 */
#define DEFAULT_MODEL 270 /* Infernus */
#define KEY_PREV 'Q'
#define KEY_NEXT 'E'
#define MODEL_MIN 170
#define MODEL_MAX 279
#define SPAWN_DISTANCE 6.5f
#define SUBTITLE_DURATION_MS 600000

typedef void *(__fastcall *GetPedFn)(void);
typedef const wchar_t *(__fastcall *GetTextFn)(void *text_mgr, const char *key);

static VCSPluginFiles g_files;
static GetPedFn g_get_player_ped;
static int g_key = DEFAULT_KEY;
static int g_model = DEFAULT_MODEL;
static volatile LONG g_last_action_tick;

static int g_mode;
static uint32_t g_current_car;
static uint32_t g_temp_car;
static uint32_t g_spawn_result;
static int g_spawn_pending;
static int g_load_pending;
static ULONGLONG g_load_started;
static ULONGLONG g_spawn_started;
static int g_spawn_model;
static int g_spawned_model;
static float g_spawn_heading;
static uint8_t *g_model_slots;

static GetTextFn g_text_get;
static void *g_text_mgr;
static const char *g_subtitle_key;
static wchar_t *g_subtitle_text;
static wchar_t g_subtitle_original[128];
static size_t g_subtitle_original_len;
static int g_subtitle_ready;
static int g_subtitle_shown;

static uintptr_t follow_jmp(uintptr_t addr)
{
    if (!addr || !vcs_memory_readable(addr, 5)) return 0;
    if (*(const uint8_t *)addr != 0xE9) return addr;
    return addr + 5 + (uintptr_t)(intptr_t)vcs_read_i32(addr + 1);
}

static int resolve_game(uintptr_t base)
{
    static const char *SIG_NEAR =
        "40 55 57 48 81 EC F8 00 00 00 48 8D 6C 24 30 "
        "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0";
    uintptr_t near_fn = 0;
    if (!vcs_find_pattern_image(base, SIG_NEAR, &near_fn)) return 0;
    if (!vcs_check_pattern(near_fn + 0x1B, "E8 ?? ?? ?? ??")) return 0;
    uintptr_t find_vehicle = (uintptr_t)((intptr_t)(near_fn + 0x20) + (intptr_t)vcs_read_i32(near_fn + 0x1C));
    uintptr_t fn = follow_jmp(find_vehicle);
    if (!fn || !vcs_check_bytes(fn + 0x1B, "\xE8", 1)) return 0;
    uintptr_t get_ped = (uintptr_t)((intptr_t)(fn + 0x20) + (intptr_t)vcs_read_i32(fn + 0x1C));
    get_ped = follow_jmp(get_ped);
    if (!get_ped) return 0;
    g_get_player_ped = (GetPedFn)get_ped;
    return 1;
}

static int resolve_streaming(uintptr_t base)
{
    static const char *SIG_HAS_MODEL_LOADED =
        "89 4C 24 08 55 57 48 81 EC F8 00 00 00 48 8D 6C 24 20 48 8D 0D ?? ?? ?? ?? "
        "E8 ?? ?? ?? ?? 48 63 85 F0 00 00 00 48 6B C0 20 48 8D 0D ?? ?? ?? ?? "
        "0F B6 44 01 10 83 F8 01 75 0C";
    uintptr_t hit = 0;
    if (!vcs_find_pattern_image(base, SIG_HAS_MODEL_LOADED, &hit)) return 0;
    uintptr_t slots = (uintptr_t)((intptr_t)(hit + 0x30) + (intptr_t)vcs_read_i32(hit + 0x2C));
    if (!slots || !vcs_memory_readable(slots + MODEL_MAX * 0x20 + 0x10, 1)) return 0;
    g_model_slots = (uint8_t *)slots;
    return 1;
}

static int model_loaded(int model)
{
    if (!g_model_slots || model < MODEL_MIN || model > MODEL_MAX) return 0;
    return *(volatile uint8_t *)(g_model_slots + (size_t)model * 0x20 + 0x10) == 1;
}

static int resolve_text(uintptr_t base)
{
    static const char *SIG_TEXT_GET =
        "48 8B 85 20 01 00 00 4C 8D 4D 04 48 8B 8D 20 01 00 00 4C 8B 41 10";
    static const char *SIG_TEXT_MGR =
        "48 8B 95 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 89 85 48 0D 00 00";
    uintptr_t m1 = 0, m2 = 0;
    if (!vcs_find_pattern_image(base, SIG_TEXT_GET, &m1)) return 0;
    if (!vcs_find_pattern_image(base, SIG_TEXT_MGR, &m2)) return 0;
    uintptr_t fn = vcs_find_function_start(base, m1);
    uintptr_t mgr = vcs_resolve_rip32(m2 + 7, 7, 3);
    if (!fn || !mgr) return 0;
    g_text_get = (GetTextFn)fn;
    g_text_mgr = (void *)mgr;
    return 1;
}

static void pick_subtitle_key(size_t min_len)
{
    if (g_subtitle_ready || !g_text_get || !g_text_mgr) return;
    static const char *candidates[] = {
        "BMX_MAL", "FED_WIS", "FEM_LOD", "FED_RES", "FEM_FRM", "ACCURA", NULL
    };
    for (int i = 0; candidates[i]; i++) {
        const wchar_t *text = g_text_get(g_text_mgr, candidates[i]);
        if (!text) continue;
        size_t len = wcslen(text);
        if (len >= min_len && len + 1 < (sizeof(g_subtitle_original) / sizeof(g_subtitle_original[0]))) {
            g_subtitle_key = candidates[i];
            g_subtitle_text = (wchar_t *)text;
            g_subtitle_original_len = len;
            memcpy(g_subtitle_original, text, (len + 1) * sizeof(wchar_t));
            g_subtitle_ready = 1;
            return;
        }
    }
}

static int player_pose(float *px, float *py, float *pz, float *fx, float *fy)
{
    if (!g_get_player_ped) return 0;
    uint8_t *ped = (uint8_t *)g_get_player_ped();
    if (!ped) return 0;
    uint8_t *obj = ped;
    if (*(volatile uint8_t *)(ped + 0x4E0) != 0) {
        obj = *(uint8_t **)(ped + 0x4D8);
        if (!obj) return 0;
    }
    *px = *(volatile float *)(obj + 0x38);
    *py = *(volatile float *)(obj + 0x3C);
    *pz = *(volatile float *)(obj + 0x40);
    *fx = *(volatile float *)(obj + 0x18);
    *fy = *(volatile float *)(obj + 0x1C);
    return 1;
}

static void restore_subtitle_text(void)
{
    if (!g_subtitle_ready || !g_subtitle_shown || !g_subtitle_text) return;
    DWORD old = 0;
    SIZE_T bytes = (g_subtitle_original_len + 1) * sizeof(wchar_t);
    if (VirtualProtect(g_subtitle_text, bytes, PAGE_READWRITE, &old)) {
        memcpy(g_subtitle_text, g_subtitle_original, bytes);
        VirtualProtect(g_subtitle_text, bytes, old, &old);
    }
    g_subtitle_shown = 0;
}

static void clear_subtitle(void)
{
    restore_subtitle_text();
    vcs_script_command(&scm_clear_prints);
}

static void show_subtitle(void)
{
    char text[64];
    snprintf(text, sizeof(text), "car model: %d  (Q/E - switch)", g_model);
    wchar_t wtext[64];
    size_t wlen = mbstowcs(wtext, text, sizeof(wtext) / sizeof(wtext[0]) - 1);
    if (wlen == (size_t)-1) return;
    wtext[wlen] = 0;
    pick_subtitle_key(wlen);
    if (!g_subtitle_ready) {
        snprintf(text, sizeof(text), "car model: %d (Q/E)", g_model);
        wlen = mbstowcs(wtext, text, sizeof(wtext) / sizeof(wtext[0]) - 1);
        if (wlen == (size_t)-1) return;
        wtext[wlen] = 0;
        pick_subtitle_key(wlen);
    }
    if (!g_subtitle_ready || !g_subtitle_key || !g_subtitle_text) return;
    if (wlen > g_subtitle_original_len) return;

    DWORD old = 0;
    SIZE_T bytes = (wlen + 1) * sizeof(wchar_t);
    if (VirtualProtect(g_subtitle_text, bytes, PAGE_READWRITE, &old)) {
        memcpy(g_subtitle_text, wtext, bytes);
        VirtualProtect(g_subtitle_text, bytes, old, &old);
        g_subtitle_shown = 1;
    }
    vcs_script_command(&scm_clear_prints);
    vcs_script_command(&scm_print_now, g_subtitle_key, SUBTITLE_DURATION_MS, 1);
}

static void despawn_current(void)
{
    if (!g_current_car) return;
    g_temp_car = g_current_car;
    g_current_car = 0;
    vcs_script_command(&scm_delete_car, &g_temp_car);
}

static int start_spawn(int model)
{
    g_spawn_model = model;
    g_spawn_result = 0;
    int ok = vcs_script_command(&scm_request_model, model);
    ok &= vcs_script_command(&scm_load_all_models_now);
    if (!ok) {
        vcs_plugin_log(g_files.log_path, "spawn request failed model=%d", model);
        return 0;
    }
    g_load_pending = 1;
    g_load_started = GetTickCount64();
    vcs_plugin_log(g_files.log_path, "request model=%d", model);
    return 1;
}

static int create_spawned_model(void)
{
    float px = 0, py = 0, pz = 0, fx = 0, fy = 1;
    if (!player_pose(&px, &py, &pz, &fx, &fy)) {
        vcs_plugin_log(g_files.log_path, "spawn failed: player pose unavailable model=%d", g_spawn_model);
        vcs_script_command(&scm_mark_model_as_no_longer_needed, g_spawn_model);
        return 0;
    }
    float heading = atan2f(-fx, fy) * 57.2957795f;
    if (heading < 0.0f) heading += 360.0f;
    heading += 90.0f;
    if (heading >= 360.0f) heading -= 360.0f;
    float x = px + fx * SPAWN_DISTANCE;
    float y = py + fy * SPAWN_DISTANCE;
    float z = pz;

    g_spawn_result = 0;
    g_spawn_heading = heading;
    int ok = vcs_script_command(&scm_create_car, g_spawn_model, (double)x, (double)y, (double)z, &g_spawn_result);
    ok &= vcs_script_command(&scm_mark_model_as_no_longer_needed, g_spawn_model);
    if (!ok) {
        g_spawn_result = 0;
        vcs_plugin_log(g_files.log_path, "spawn command failed model=%d", g_spawn_model);
        return 0;
    }
    g_spawn_pending = 1;
    g_spawn_started = GetTickCount64();
    vcs_plugin_log(g_files.log_path, "spawn model=%d player=(%.1f %.1f %.1f) fwd=(%.2f %.2f) car_pos=(%.1f %.1f %.1f) heading=%.1f",
                   g_spawn_model, px, py, pz, fx, fy, x, y, z, heading);
    return 1;
}

static void enter_mode(void)
{
    g_mode = 1;
    show_subtitle();
    if (!g_spawn_pending && !g_load_pending) {
        despawn_current();
        start_spawn(g_model);
    }
    vcs_plugin_log(g_files.log_path, "mode entered model=%d", g_model);
}

static void leave_mode(void)
{
    g_mode = 0;
    clear_subtitle();
    if (g_load_pending) {
        vcs_script_command(&scm_mark_model_as_no_longer_needed, g_spawn_model);
        g_load_pending = 0;
    }
    vcs_plugin_log(g_files.log_path, "mode left, car handle=0x%x", g_current_car);
    g_current_car = 0;
}

static void cycle_model(int direction)
{
    if (!g_mode) return;
    int model = g_model + direction;
    if (model > MODEL_MAX) model = MODEL_MIN;
    if (model < MODEL_MIN) model = MODEL_MAX;
    g_model = model;
    show_subtitle();
    if (!g_spawn_pending && !g_load_pending) {
        despawn_current();
        start_spawn(g_model);
    }
    vcs_plugin_log(g_files.log_path, "model changed to %d", g_model);
}

static DWORD WINAPI key_thread(LPVOID arg)
{
    (void)arg;
    int prev_toggle = 0, prev_left = 0, prev_right = 0;
    for (;;) {
        int toggle = (GetAsyncKeyState(g_key) & 0x8000) != 0;
        int left = (GetAsyncKeyState(KEY_PREV) & 0x8000) != 0;
        int right = (GetAsyncKeyState(KEY_NEXT) & 0x8000) != 0;

        if (toggle && !prev_toggle) {
            LONG last = g_last_action_tick;
            if (!last || (ULONG)(GetTickCount() - (ULONG)last) >= 150u) {
                g_last_action_tick = (LONG)GetTickCount();
                if (g_mode) leave_mode(); else enter_mode();
            }
        }
        if (g_mode) {
            if (left && !prev_left) cycle_model(-1);
            if (right && !prev_right) cycle_model(+1);
        }
        if (g_load_pending) {
            ULONGLONG now = GetTickCount64();
            if (model_loaded(g_spawn_model)) {
                g_load_pending = 0;
                if (!g_mode || g_model != g_spawn_model) {
                    vcs_script_command(&scm_mark_model_as_no_longer_needed, g_spawn_model);
                    if (g_mode) start_spawn(g_model);
                } else {
                    create_spawned_model();
                }
            } else if (now - g_load_started >= 4000) {
                vcs_plugin_log(g_files.log_path, "model load timeout model=%d", g_spawn_model);
                g_load_pending = 0;
                vcs_script_command(&scm_mark_model_as_no_longer_needed, g_spawn_model);
                if (g_mode) start_spawn(g_model);
            }
        }
        if (g_spawn_pending) {
            uint32_t res = *(volatile uint32_t *)&g_spawn_result;
            if (res != 0) {
                g_spawn_pending = 0;
                g_spawn_result = 0;
                g_current_car = res;
                g_spawned_model = g_spawn_model;
                g_temp_car = g_current_car;
                vcs_script_command(&scm_set_car_heading, &g_temp_car, (double)g_spawn_heading);
                vcs_plugin_log(g_files.log_path, "spawn done handle=0x%x model=%d", res, g_spawned_model);
                if (g_mode && g_model != g_spawned_model) {
                    despawn_current();
                    start_spawn(g_model);
                    show_subtitle();
                }
            } else if (GetTickCount64() - g_spawn_started >= 4000) {
                vcs_plugin_log(g_files.log_path, "spawn timeout model=%d", g_spawn_model);
                g_spawn_pending = 0;
                g_spawn_result = 0;
                if (g_mode) start_spawn(g_model);
            }
        }
        prev_toggle = toggle;
        prev_left = left;
        prev_right = right;
        Sleep(25);
    }
    return 0;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 2) return;
    if (!vcs_plugin_files_init(&g_files, (const void *)&VCSPLUGIN_Init, "carspawn")) return;
    g_key = vcs_cfg_get_int(g_files.cfg_path, "CarSpawn", "key", DEFAULT_KEY, 1, 254);
    g_model = vcs_cfg_get_int(g_files.cfg_path, "CarSpawn", "model", DEFAULT_MODEL, MODEL_MIN, MODEL_MAX);
    if (!vcs_script_init(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "vcs_script_init failed");
        return;
    }
    if (!resolve_game(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "findped signature resolve failed");
        return;
    }
    if (!resolve_streaming(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "streaming signature resolve failed");
        return;
    }
    if (!resolve_text(ctx->base)) {
        vcs_plugin_log(g_files.log_path, "subtitle text resolve failed (continuing without subtitle)");
    }
    vcs_plugin_log(g_files.log_path, "init ok key=0x%02x prev=%c next=%c model=%d getped=%p subtitle=%s",
                   (unsigned)g_key, KEY_PREV, KEY_NEXT, g_model, (void *)g_get_player_ped,
                   g_text_get ? "ready" : "none");
    HANDLE th = CreateThread(NULL, 0, key_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
