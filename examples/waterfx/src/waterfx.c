#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <d3d9.h>
#include "../../../include/vcsplugin.h"
#include "../../../include/vcsmemory.h"
#include "water_shaders.h"



typedef void (__fastcall *EngineSetStateFn)(int state, void *value);
typedef HRESULT (WINAPI *DrawPrimFn)(void *self, D3DPRIMITIVETYPE type, UINT startVertex, UINT primCount);
typedef HRESULT (WINAPI *DrawIdxPrimFn)(void *self, D3DPRIMITIVETYPE type, INT baseVertexIndex, UINT minVertexIndex, UINT numVertices, UINT startIndex, UINT primCount);
typedef HRESULT (WINAPI *DrawPrimUPFn)(void *self, D3DPRIMITIVETYPE type, UINT primCount, const void *vertexData, UINT stride);
typedef HRESULT (WINAPI *DrawIdxPrimUPFn)(void *self, D3DPRIMITIVETYPE type, UINT minVertexIndex, UINT numVertices, UINT primCount, const void *indexData, D3DFORMAT indexFormat, const void *vertexData, UINT vertexStride);
typedef HRESULT (WINAPI *GetShaderFn)(void *self, void **shader);
typedef HRESULT (WINAPI *SetShaderFn)(void *self, void *shader);
typedef HRESULT (WINAPI *SetConstFn)(void *self, DWORD start, const float *data, UINT count);
typedef HRESULT (WINAPI *GetConstFn)(void *self, DWORD start, float *data, UINT count);
typedef HRESULT (WINAPI *CreatePSFn)(void *self, const DWORD *func, void **shader);
typedef HRESULT (WINAPI *CreateVSFn)(void *self, const DWORD *func, void **shader);
typedef HRESULT (WINAPI *GetTextureFn)(void *self, DWORD stage, void **tex);
typedef HRESULT (WINAPI *GetRenderStateFn)(void *self, D3DRENDERSTATETYPE rs, DWORD *val);
typedef HRESULT (WINAPI *SetRenderStateFn)(void *self, D3DRENDERSTATETYPE rs, DWORD val);
typedef HRESULT (WINAPI *GetRenderTargetFn)(void *self, DWORD idx, void **surf);
typedef HRESULT (WINAPI *CreateTextureFn)(void *self, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, void **tex, void *shared);
typedef HRESULT (WINAPI *GetSurfaceLevelFn)(void *tex, UINT level, void **surf);
typedef HRESULT (WINAPI *StretchRectFn)(void *self, void *src, const RECT *sr, void *dst, const RECT *dr, D3DTEXTUREFILTERTYPE filter);
typedef HRESULT (WINAPI *SetTextureFn2)(void *self, DWORD stage, void *tex);
typedef HRESULT (WINAPI *SetSamplerStateFn)(void *self, DWORD stage, D3DSAMPLERSTATETYPE type, DWORD val);
typedef ULONG (WINAPI *ReleaseObjFn)(void *obj);
typedef HRESULT (WINAPI *GetDescFn)(void *surf, D3DSURFACE_DESC *desc);
typedef HRESULT (WINAPI *EndSceneFn)(void *self);
typedef HRESULT (WINAPI *ResetFn)(void *self, D3DPRESENT_PARAMETERS *pp);
typedef HRESULT (WINAPI *GetCreationParamsFn)(void *self, D3DDEVICE_CREATION_PARAMETERS *cp);
typedef HRESULT (WINAPI *GetDevStateFn)(void *self, DWORD cbData, void *data);
typedef HRESULT (WINAPI *GetDevDataFn)(void *self, DWORD cbObjectData, void *data, DWORD *pdwInOut, DWORD flags);
typedef void (__fastcall *TexSetupFn)(void *slot, const char *name, const char *nameA);
typedef void (__fastcall *DrawSlotFn)(void *slot);
typedef void (__fastcall *SetGameCursorFn)(float *pos);
typedef void *(__fastcall *FindPedFn)(void);
typedef HRESULT (WINAPI *DirectInput8CreateFn)(HINSTANCE, DWORD, const void *, void **, void *);
typedef HRESULT (WINAPI *DICreateDeviceFn)(void *self, const void *rguid, void **out, void *unk);
typedef HRESULT (WINAPI *DIGetDeviceStateFn)(void *self, DWORD cbData, void *data);
typedef HRESULT (WINAPI *DIGetDeviceDataFn)(void *self, DWORD cbObjectData, void *data, DWORD *pdwInOut, DWORD flags);

static void patch_slot(void **vtbl, int slot, void *newfn, void **oldfn);
static void patch_device(void *dev);
static uintptr_t g_base;
static uintptr_t g_engine_global_addr;
static uintptr_t g_camera_global_addr;
static uintptr_t g_water_raster_addr[4];
static uintptr_t g_find_ped_addr;
static uintptr_t g_water_radius_addr;
static uintptr_t g_water_near_addr;
static uintptr_t g_detail_cutoff_addr;
static char g_plugins_dir[MAX_PATH];
static char g_cfg_path[MAX_PATH];
static char g_log_path[MAX_PATH];

static EngineSetStateFn g_orig_setstate;
static DrawPrimFn g_orig_drawprim;
static DrawIdxPrimFn g_orig_drawidx;
static DrawPrimUPFn g_orig_drawprimup;
static DrawIdxPrimUPFn g_orig_drawidxup;
static GetShaderFn g_get_ps, g_get_vs;
static SetShaderFn g_set_ps, g_set_vs;
static SetConstFn g_set_ps_const, g_set_vs_const, g_set_vs_const_hw;
static GetConstFn g_get_vs_const_hw;
static GetConstFn g_get_ps_const;
static GetTextureFn g_get_texture;
static EndSceneFn g_orig_endscene;
static ResetFn g_orig_reset;
static GetDevStateFn g_orig_getdevstate;
static GetDevDataFn g_orig_getdevdata;
static DirectInput8CreateFn g_orig_dinputcreate;
static DICreateDeviceFn g_orig_dicreatedevice;
static uintptr_t *g_dinput_iat_slot;
static void **g_di_vtbls[8];
static DIGetDeviceStateFn g_di_orig_state[8];
static DIGetDeviceDataFn g_di_orig_data[8];
static int g_di_vtbl_count;
static volatile long g_dinput_patched;
static TexSetupFn g_orig_texsetup;
static DrawSlotFn g_orig_drawslot;
static SetGameCursorFn g_set_game_cursor;
static volatile long g_suppress_cursor_draw;
static volatile long g_cursor_slot_logged;
static volatile LONGLONG g_cursor_last_bound;
static void *g_mouse_slot;
static void *g_cursor_tex[4];
static volatile long g_cursor_skipped;
static DWORD g_saved_ab, g_saved_at, g_saved_src, g_saved_dst;
static int g_force_opaque;
static void *g_refl_tex, *g_refl_surf, *g_old_tex1;
static int g_refl_mips;
static int g_refl_log_pre, g_refl_log_water;
static volatile long g_refl_frame_captured;
static float g_ped_x, g_ped_y, g_ped_z; static int g_ped_pos_valid;
static FindPedFn g_find_ped_dbg;
static UINT g_refl_w, g_refl_h; static D3DFORMAT g_refl_fmt; static int g_refl_fail_logged;
static GetRenderTargetFn g_get_rt; static CreateTextureFn g_create_tex; static StretchRectFn g_stretch_rect;
static SetTextureFn2 g_set_tex2; static SetSamplerStateFn g_set_samp;
static void *g_water_tex[4];
static void *g_dev;

static void *g_water_ps, *g_water_vs;
static volatile long g_water_active;
static volatile long g_patched;
static volatile long g_logged_draw;
static void *g_seen_combos[32][3];
static int g_seen_combo_n;

extern int g_enable;
extern float g_wave_scale, g_wave_speed, g_normal_strength, g_spec_strength, g_spec_power, g_fresnel_strength, g_alpha_scale;
extern float g_ripple_strength;
extern float g_detail_distance;
extern float g_bright_distance;
extern float g_sky_r, g_sky_g, g_sky_b;
extern float g_tint_r, g_tint_g, g_tint_b;
extern float g_spec_r, g_spec_g, g_spec_b;
extern float g_light_r, g_light_g, g_light_b;
extern int g_water_transparent;
extern float g_w_radius_base, g_w_radius_max, g_w_height_scale, g_w_height_range;
extern float g_w_near_radius, g_w_near_boat, g_w_near_margin, g_w_detail_radius;
extern float g_w_alpha_offset, g_w_alpha_min, g_w_alpha_slope, g_w_height_min, g_w_height_max;
extern void wfx_ui_init(void *hwnd, void *dev);
extern void wfx_ui_frame(void);
extern int wfx_menu_open(void);
extern void wfx_ui_pre_reset(void);
extern void wfx_ui_post_reset(void);
extern void wfx_ui_feed_mouse(int dx, int dy, int wheel, int buttons);
extern void wfx_ui_get_mouse(float *x, float *y);
extern void wfx_ui_set_game_cursor(int visible);
static DWORD g_last_cfg_check;
static int g_cfg_loaded;

static void logline(const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf)-2, fmt, ap); va_end(ap);
    if (n < 0) return; if (n > (int)sizeof(buf)-2) n = (int)sizeof(buf)-2;
    buf[n++]='\n';
    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) { SetFilePointer(h,0,NULL,FILE_END); DWORD w; WriteFile(h,buf,n,&w,NULL); CloseHandle(h); }
}

void wfx_game_get_cursor(float *x, float *y) {
    *x = 0; *y = 0;
}

typedef struct {
    float radius_base, radius_max, height_scale, height_range;
    float near_radius, near_boat, near_margin;
    float detail_cutoff_sq;
    float alpha_offset, alpha_min, alpha_slope;
    float height_min, height_max;
} WaterTune;
static WaterTune *g_wt;
static float *g_detail_cutoff_ptr;
static int g_new_build;

static int redirect_rip_load(uintptr_t instr, int disp_off, int instr_len, uint32_t expected_disp, const void *dst) {
    if (*(int32_t *)(instr + disp_off) != (int32_t)expected_disp) return 0;
    int32_t newdisp = (int32_t)((intptr_t)dst - (intptr_t)(instr + instr_len));
    DWORD old;
    if (!VirtualProtect((void *)instr, instr_len, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *(int32_t *)(instr + disp_off) = newdisp;
    VirtualProtect((void *)instr, instr_len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)instr, instr_len);
    return 1;
}

static void install_water_tune(void) {
    if (g_wt) return;
    void *mem = NULL;
    for (int i = 1; i < 0x800 && !mem; i++) {
        uintptr_t cand = (g_base - (uintptr_t)i * 0x100000) & ~0xffffULL;
        void *p = VirtualAlloc((void*)cand, 0x1000, MEM_COMMIT|MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { mem = p; break; }
        cand = (g_base + (uintptr_t)i * 0x100000) & ~0xffffULL;
        p = VirtualAlloc((void*)cand, 0x1000, MEM_COMMIT|MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { mem = p; break; }
    }
    if (!mem) { logline("water tune alloc failed"); return; }
    g_wt = (WaterTune *)mem;
    g_wt->radius_base = g_w_radius_base;
    g_wt->radius_max = g_w_radius_max;
    g_wt->height_scale = g_w_height_scale;
    g_wt->height_range = g_w_height_range;
    g_wt->near_radius = g_w_near_radius;
    g_wt->near_boat = g_w_near_boat;
    g_wt->near_margin = g_w_near_margin;
    g_wt->detail_cutoff_sq = g_w_detail_radius * g_w_detail_radius;
    g_wt->alpha_offset = g_w_alpha_offset;
    g_wt->alpha_min = g_w_alpha_min;
    g_wt->alpha_slope = g_w_alpha_slope;
    g_wt->height_min = g_w_height_min;
    g_wt->height_max = g_w_height_max;

    struct { uintptr_t rva; int disp_off; int len; uint32_t orig_disp; void *dst; } sites[] = {
        {0x212301, 5, 9, 0x000f28ae, &g_wt->near_boat},
        {0x21230c, 5, 9, 0x000f0e9f, &g_wt->near_radius},
        {0x21231d, 4, 8, 0x000f0e97, &g_wt->near_margin},
        {0x21239d, 4, 8, 0x000f796b, &g_wt->radius_base},
        {0x2123b0, 4, 8, 0x000f1f9c, &g_wt->radius_max},
        {0x2123be, 4, 8, 0x000f0e5a, &g_wt->height_scale},
        {0x2123c6, 4, 8, 0x000f0dde, &g_wt->height_range},
        {0x2123ce, 4, 8, 0x000f793a, &g_wt->radius_base},
        {0x213990, 4, 8, 0x000f6378, &g_wt->radius_base},
        {0x2139a3, 4, 8, 0x000f09a9, &g_wt->radius_max},
        {0x2139b1, 4, 8, 0x000ef867, &g_wt->height_scale},
        {0x2139b9, 4, 8, 0x000ef7eb, &g_wt->height_range},
        {0x2139c1, 4, 8, 0x000f6347, &g_wt->radius_base},
        {0x211dde, 4, 8, 0x000f13d6, &g_wt->near_margin},
        {0x212766, 3, 7, 0x000fc8ab, &g_wt->detail_cutoff_sq},
        {0x213db9, 5, 9, 0x000fb256, &g_wt->detail_cutoff_sq},
        {0x210c90, 4, 8, 0x00189188, &g_wt->alpha_offset},
        {0x210c98, 5, 9, 0x00189183, &g_wt->alpha_min},
        {0x210ca6, 5, 9, 0x0018916d, &g_wt->alpha_slope},
        {0x212388, 4, 8, 0x000e592c, &g_wt->height_min},
        {0x2123a7, 3, 7, 0x000e09da, &g_wt->height_max},
        {0x213983, 4, 8, 0x000e4331, &g_wt->height_min},
        {0x21399a, 3, 7, 0x000df3e7, &g_wt->height_max},
    };
    int ok = 0, fail = 0;
    for (unsigned i = 0; i < sizeof(sites)/sizeof(sites[0]); i++) {
        if (redirect_rip_load(g_base + sites[i].rva, sites[i].disp_off, sites[i].len, sites[i].orig_disp, sites[i].dst)) ok++; else fail++;
    }
    logline("water tune installed ok=%d fail=%d", ok, fail);
}

static void sync_water_tune(void) {
    if (!g_wt) return;
    g_wt->radius_base = g_w_radius_base < 100.0f ? 100.0f : g_w_radius_base;
    g_wt->radius_max = g_w_radius_max < g_wt->radius_base ? g_wt->radius_base : g_w_radius_max;
    g_wt->height_scale = g_w_height_scale;
    g_wt->height_range = g_w_height_range < 1.0f ? 1.0f : g_w_height_range;
    g_wt->near_radius = g_w_near_radius < 1.0f ? 1.0f : g_w_near_radius;
    g_wt->near_boat = g_w_near_boat < 1.0f ? 1.0f : g_w_near_boat;
    g_wt->near_margin = g_w_near_margin < 0.0f ? 0.0f : g_w_near_margin;
    float dr = g_w_detail_radius < 10.0f ? 10.0f : g_w_detail_radius;
    g_wt->detail_cutoff_sq = dr * dr;
    g_wt->alpha_offset = g_w_alpha_offset;
    g_wt->alpha_min = g_w_alpha_min;
    g_wt->alpha_slope = g_w_alpha_slope < 0.0001f ? 0.0001f : g_w_alpha_slope;
    g_wt->height_min = g_w_height_min;
    g_wt->height_max = g_w_height_max < g_w_height_min ? g_w_height_min : g_w_height_max;
    if (g_detail_cutoff_ptr) {
        float dr2 = g_w_detail_radius < 10.0f ? 10.0f : g_w_detail_radius;
        *g_detail_cutoff_ptr = dr2 * dr2;
    }
}

static float __fastcall hook_water_radius_new(void) {
    float h = *(float *)(g_camera_global_addr + 0x38);
    float base = g_w_radius_base, mx = g_w_radius_max;
    float hmin = g_w_height_min, hmax = g_w_height_max;
    float scale = g_w_height_scale, range = g_w_height_range;
    if (hmin < 0.0f) hmin = 0.0f;
    if (hmax < hmin) hmax = hmin;
    if (range < 1.0f) range = 1.0f;
    if (mx < base) mx = base;
    if (h < hmin) return base;
    if (h <= hmax) return (h - hmin) * scale / range + base;
    return mx;
}

static float __fastcall hook_water_near_new(void) {
    FindPedFn findped = (FindPedFn)g_find_ped_addr;
    void *ped = findped ? findped() : 0;
    if (ped) {
        int st = *(int *)((char *)ped + 864);
        if (st == 1 || st == 6) return g_w_near_boat;
    }
    return g_w_near_radius;
}

static int resolve_addresses(void)
{
    const char *sig_init =
        "48 89 4C 24 08 55 57 48 81 EC 28 01 00 00 48 8D 6C 24 20 "
        "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 05 ?? ?? ?? ?? 00 00 00 00";
    const char *sig_raster =
        "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ??";
    const char *sig_radius =
        "40 55 57 48 81 EC F8 00 00 00 48 8D 6C 24 30 "
        "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? F3 0F 10 05";
    const char *sig_near =
        "40 55 57 48 81 EC F8 00 00 00 48 8D 6C 24 30 "
        "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0";
    const char *sig_engine =
        "48 8B 05 ?? ?? ?? ?? 48 8B 00 48 89 85 C8 00 00 00 "
        "48 8B 95 C8 01 00 00 48 8D 4D 10 E8 ?? ?? ?? ??";
    const char *sig_detail =
        "F3 0F 10 85 A4 02 00 00 0F 2F 05 ?? ?? ?? ?? 72 05 E9";
    uintptr_t init_fn = 0, radius = 0, near_fn = 0, engine_match = 0, detail_match = 0;
    if (!vcs_find_pattern_image(g_base, sig_init, &init_fn)) return 0;
    uintptr_t fs = init_fn, fe = init_fn + 0x1d0;
    vcs_function_bounds(g_base, init_fn, &fs, &fe);
    uintptr_t stores[8] = {0};
    if (vcs_find_pattern_all_in_range(fs, fe, sig_raster, stores, 8) < 4) return 0;
    for (int i = 0; i < 4; i++) {
        uintptr_t st = stores[i];
        if (!vcs_check_pattern(st, sig_raster)) return 0;
        g_water_raster_addr[i] = vcs_rip_target(st + 12, 7, vcs_read_i32(st + 15));
        if (!g_water_raster_addr[i]) return 0;
    }
    if (!vcs_find_pattern_image(g_base, sig_radius, &radius)) return 0;
    if (!vcs_find_pattern_image(g_base, sig_near, &near_fn)) return 0;
    if (!vcs_check_pattern(radius + 0x1b, "48 8D 0D ?? ?? ?? ??")) return 0;
    g_camera_global_addr = vcs_rip_target(radius + 0x1b, 7, vcs_read_i32(radius + 0x1e));
    if (!g_camera_global_addr) return 0;
    if (!vcs_check_pattern(near_fn + 0x1b, "E8 ?? ?? ?? ??")) return 0;
    g_find_ped_addr = (uintptr_t)((intptr_t)(near_fn + 0x20) + (intptr_t)vcs_read_i32(near_fn + 0x1c));
    if (!g_find_ped_addr) return 0;
    if (!vcs_find_pattern_image(g_base, sig_engine, &engine_match)) return 0;
    g_engine_global_addr = vcs_resolve_rip32(engine_match, 7, 3);
    if (!vcs_find_pattern_image(g_base, sig_detail, &detail_match)) return 0;
    g_detail_cutoff_addr = vcs_resolve_rip32(detail_match + 8, 7, 3);
    if (!g_engine_global_addr || !g_detail_cutoff_addr) return 0;
    g_water_radius_addr = radius;
    g_water_near_addr = near_fn;
    return 1;
}

static int install_new_tuning(void) {
    const char *prologue = "40 55 57 48 81 EC F8 00 00 00";
    void *t1 = NULL, *t2 = NULL;
    if (!vcs_install_hook(g_base, g_water_radius_addr, prologue, (void *)&hook_water_radius_new, &t1)) return 0;
    if (!vcs_install_hook(g_base, g_water_near_addr, prologue, (void *)&hook_water_near_new, &t2)) return 0;
    g_detail_cutoff_ptr = (float *)g_detail_cutoff_addr;
    DWORD old;
    if (VirtualProtect(g_detail_cutoff_ptr, 4, PAGE_READWRITE, &old)) {
        /* keep writable so sync_water_tune can update it */
    } else {
        g_detail_cutoff_ptr = NULL;
    }
    logline("new tuning hooks: radius=%p near=%p cutoff=%p", t1, t2, g_detail_cutoff_ptr);
    return 1;
}

static void load_cfg(void) {
    char buf[1024];
    HANDLE h = CreateFileA(g_cfg_path, GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = 0; ReadFile(h, buf, sizeof(buf)-1, &n, NULL); CloseHandle(h);
    buf[n] = 0;
    int first = !g_cfg_loaded;
    g_cfg_loaded = 1;
    char *p = buf;
    while (p && *p) {
        while (*p==' '||*p=='\t'||*p=='\r'||*p=='\n') p++;
        if (!*p) break;
        char *line = p;
        char *nl = strpbrk(p, "\r\n");
        if (nl) { *nl = 0; p = nl + 1; } else p = NULL;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line; char *val = eq + 1;
        while (*key==' '||*key=='\t') key++;
        while (*val==' '||*val=='\t') val++;
        if (!strcmp(key, "wave_scale")) g_wave_scale = (float)atof(val);
        else if (!strcmp(key, "normal_strength")) g_normal_strength = (float)atof(val);
        else if (!strcmp(key, "spec_strength")) g_spec_strength = (float)atof(val);
        else if (!strcmp(key, "fresnel_strength")) g_fresnel_strength = (float)atof(val);
        else if (!strcmp(key, "ripple_strength")) g_ripple_strength = (float)atof(val);
        else if (!strcmp(key, "detail_distance")) g_detail_distance = (float)atof(val);
        else if (!strcmp(key, "bright_distance")) g_bright_distance = (float)atof(val);
        else if (!strcmp(key, "sky_r")) g_sky_r = (float)atof(val);
        else if (!strcmp(key, "sky_g")) g_sky_g = (float)atof(val);
        else if (!strcmp(key, "sky_b")) g_sky_b = (float)atof(val);
        else if (!strcmp(key, "tint_r")) g_tint_r = (float)atof(val);
        else if (!strcmp(key, "tint_g")) g_tint_g = (float)atof(val);
        else if (!strcmp(key, "tint_b")) g_tint_b = (float)atof(val);
        else if (!strcmp(key, "spec_r")) g_spec_r = (float)atof(val);
        else if (!strcmp(key, "spec_g")) g_spec_g = (float)atof(val);
        else if (!strcmp(key, "spec_b")) g_spec_b = (float)atof(val);
        else if (!strcmp(key, "light_r")) g_light_r = (float)atof(val);
        else if (!strcmp(key, "light_g")) g_light_g = (float)atof(val);
        else if (!strcmp(key, "light_b")) g_light_b = (float)atof(val);
        else if (!strcmp(key, "transparent")) g_water_transparent = atoi(val);
        else if (!strcmp(key, "w_radius_base")) g_w_radius_base = (float)atof(val);
        else if (!strcmp(key, "w_radius_max")) g_w_radius_max = (float)atof(val);
        else if (!strcmp(key, "w_height_scale")) g_w_height_scale = (float)atof(val);
        else if (!strcmp(key, "w_height_range")) g_w_height_range = (float)atof(val);
        else if (!strcmp(key, "w_near_radius")) g_w_near_radius = (float)atof(val);
        else if (!strcmp(key, "w_near_boat")) g_w_near_boat = (float)atof(val);
        else if (!strcmp(key, "w_near_margin")) g_w_near_margin = (float)atof(val);
        else if (!strcmp(key, "w_detail_radius")) g_w_detail_radius = (float)atof(val);
        else if (!strcmp(key, "w_alpha_offset")) g_w_alpha_offset = (float)atof(val);
        else if (!strcmp(key, "w_alpha_min")) g_w_alpha_min = (float)atof(val);
        else if (!strcmp(key, "w_alpha_slope")) g_w_alpha_slope = (float)atof(val);
        else if (!strcmp(key, "w_height_min")) g_w_height_min = (float)atof(val);
        else if (!strcmp(key, "w_height_max")) g_w_height_max = (float)atof(val);
        else if (!strcmp(key, "enable")) { g_enable = atoi(val); }
    }
}

void water_log_line(const char *s) { logline("%s", s); }

static char g_last_cfg_raw[1536];
static int g_cfg_reload_init = 0;

static void check_cfg_reload(void) {
    HANDLE h = CreateFileA(g_cfg_path, GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    char buf[1536]; DWORD n = 0;
    ReadFile(h, buf, sizeof(buf)-1, &n, NULL); CloseHandle(h);
    buf[n] = 0;
    if (!g_cfg_reload_init) {
        g_cfg_reload_init = 1;
        strncpy(g_last_cfg_raw, buf, sizeof(g_last_cfg_raw)-1);
        g_last_cfg_raw[sizeof(g_last_cfg_raw)-1] = 0;
        return;
    }
    if (strcmp(buf, g_last_cfg_raw) != 0) {
        strncpy(g_last_cfg_raw, buf, sizeof(g_last_cfg_raw)-1);
        g_last_cfg_raw[sizeof(g_last_cfg_raw)-1] = 0;
        g_cfg_loaded = 0;
        load_cfg();
        g_cfg_loaded = 1;
        logline("cfg reloaded");
    }
}

void water_save_cfg(void) {
    char buf[1024];
    int n = snprintf(buf, sizeof(buf),
        "enable=%d\nwave_scale=%.4f\nwave_speed=%.4f\nnormal_strength=%.4f\n"
        "spec_strength=%.4f\nspec_power=%.4f\nfresnel_strength=%.4f\nalpha_scale=%.4f\n"
        "ripple_strength=%.4f\ndetail_distance=%.4f\nbright_distance=%.4f\n"
        "sky_r=%.4f\nsky_g=%.4f\nsky_b=%.4f\n"
        "tint_r=%.4f\ntint_g=%.4f\ntint_b=%.4f\n"
        "spec_r=%.4f\nspec_g=%.4f\nspec_b=%.4f\nlight_r=%.4f\nlight_g=%.4f\nlight_b=%.4f\ntransparent=%d\n"
        "w_radius_base=%.4f\nw_radius_max=%.4f\nw_height_scale=%.4f\nw_height_range=%.4f\n"
        "w_near_radius=%.4f\nw_near_boat=%.4f\nw_near_margin=%.4f\nw_detail_radius=%.4f\n"
        "w_alpha_offset=%.4f\nw_alpha_min=%.4f\nw_alpha_slope=%.4f\nw_height_min=%.4f\nw_height_max=%.4f\n",
        g_enable, g_wave_scale, g_wave_speed, g_normal_strength,
        g_spec_strength, g_spec_power, g_fresnel_strength, g_alpha_scale,
        g_ripple_strength, g_detail_distance, g_bright_distance, g_sky_r, g_sky_g, g_sky_b,
        g_tint_r, g_tint_g, g_tint_b,
        g_spec_r, g_spec_g, g_spec_b, g_light_r, g_light_g, g_light_b, g_water_transparent,
        g_w_radius_base, g_w_radius_max, g_w_height_scale, g_w_height_range,
        g_w_near_radius, g_w_near_boat, g_w_near_margin, g_w_detail_radius,
        g_w_alpha_offset, g_w_alpha_min, g_w_alpha_slope, g_w_height_min, g_w_height_max);
    HANDLE h = CreateFileA(g_cfg_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, buf, (DWORD)n, &w, NULL); CloseHandle(h); }
}

static int is_water_raster(void *val) {
    if (!val) return 0;
    void **globals = (void **)(uintptr_t)val; // unused
    (void)globals;
    for (int i = 0; i < 4; i++)
        if (g_water_raster_addr[i] && val == *(void **)g_water_raster_addr[i]) return 1;
    return 0;
}

static int water_raster_index(void *val) {
    if (!val) return -1;
    for (int i = 0; i < 4; i++) {
        if (g_water_raster_addr[i] && val == *(void **)g_water_raster_addr[i]) return i;
    }
    return -1;
}

static void __fastcall hook_texsetup(void *slot, const char *name, const char *nameA) {
    g_orig_texsetup(slot, name, nameA);
    if (name && strcmp(name, "mouse") == 0) {
        g_mouse_slot = slot;
        void *tex = *(void **)slot;
        void *ras = tex ? *(void **)tex : NULL;
        logline("mouse slot=%p tex=%p raster=%p", slot, tex, ras);
    }
}

static void __fastcall hook_drawslot(void *slot) {
    g_orig_drawslot(slot);
}

static int is_cursor_tex(void *self) {
    if (!g_get_texture) return 0;
    void *cur = NULL;
    g_get_texture(self, 0, &cur);
    if (!cur) return 0;
    for (int i = 0; i < 4; i++) if (g_cursor_tex[i] && g_cursor_tex[i] == cur) return 1;
    return 0;
}

static void __fastcall hook_setstate(int state, void *value) {
    g_orig_setstate(state, value);
    if (state == 0 && g_get_texture && g_dev) {
        if (g_mouse_slot) {
            void *mtex = *(void **)g_mouse_slot;
            void *mras = mtex ? *(void **)mtex : NULL;
            if (mras && value == mras) {
                InterlockedExchange64(&g_cursor_last_bound, (LONGLONG)GetTickCount64());
                void *ct = NULL;
                g_get_texture(g_dev, 0, &ct);
                if (ct) {
                    int found = 0;
                    for (int i = 0; i < 4; i++) if (g_cursor_tex[i] == ct) found = 1;
                    if (!found) {
                        for (int i = 0; i < 4; i++) if (!g_cursor_tex[i]) { g_cursor_tex[i] = ct; break; }
                        logline("cursor d3d tex=%p raster=%p", ct, value);
                    }
                }
            }
        }
        int idx = water_raster_index(value);
        if (idx >= 0) {
            void *tex = NULL;
            g_get_texture(g_dev, 0, &tex);
            if (tex && tex != g_water_tex[idx]) {
                g_water_tex[idx] = tex;
                logline("water tex[%d] raster=%p tex=%p", idx, value, tex);
            }
        }
    }
}

static void * volatile g_old_ps, * volatile g_old_vs;

static int capture_reflection(void *dev);
static void maybe_capture_before_player(void *self);

static int maybe_begin_water(void *self) {
    if (!g_enable || !g_water_ps || !g_water_vs) return 0;
    if (!g_get_ps || !g_set_ps || !g_set_vs || !g_set_ps_const) return 0;
    void *curtex = NULL;
    if (g_get_texture) g_get_texture(self, 0, &curtex);
    int isw = 0;
    for (int i = 0; i < 4; i++) if (g_water_tex[i] && curtex == g_water_tex[i]) isw = 1;
    if (!isw) return 0;
    if (curtex == g_water_tex[0]) {
        void **dv = *(void ***)self;
        GetRenderStateFn grs = (GetRenderStateFn)dv[58];
        SetRenderStateFn srs = (SetRenderStateFn)dv[57];
        if (grs && srs) {
            grs(self, D3DRS_ALPHABLENDENABLE, &g_saved_ab);
            grs(self, D3DRS_SRCBLEND, &g_saved_src);
            grs(self, D3DRS_DESTBLEND, &g_saved_dst);
            grs(self, D3DRS_ALPHATESTENABLE, &g_saved_at);
            if (g_water_transparent) {
                srs(self, D3DRS_ALPHABLENDENABLE, TRUE);
                srs(self, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
                srs(self, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            } else {
                srs(self, D3DRS_ALPHABLENDENABLE, FALSE);
            }
            srs(self, D3DRS_ALPHATESTENABLE, FALSE);
            g_force_opaque = 1;
        }
    }
    void *old_ps = NULL, *old_vs = NULL;
    g_get_ps(self, &old_ps);
    g_get_vs(self, &old_vs);
    InterlockedExchangePointer(&g_old_ps, old_ps);
    InterlockedExchangePointer(&g_old_vs, old_vs);
    {
        int found = 0;
        for (int i = 0; i < g_seen_combo_n; i++)
            if (g_seen_combos[i][0] == old_ps && g_seen_combos[i][1] == old_vs && g_seen_combos[i][2] == curtex) found = 1;
        if (!found && g_seen_combo_n < 32) {
            g_seen_combos[g_seen_combo_n][0] = old_ps;
            g_seen_combos[g_seen_combo_n][1] = old_vs;
            g_seen_combos[g_seen_combo_n][2] = curtex;
            DWORD rs_ab=0, rs_src=0, rs_dst=0, rs_zen=0, rs_zw=0, rs_at=0, rs_fog=0;
            void **dv = *(void ***)self;
            GetRenderStateFn grs = (GetRenderStateFn)dv[58];
            if (grs) {
                grs(self, D3DRS_ALPHABLENDENABLE, &rs_ab);
                grs(self, D3DRS_SRCBLEND, &rs_src);
                grs(self, D3DRS_DESTBLEND, &rs_dst);
                grs(self, D3DRS_ZENABLE, &rs_zen);
                grs(self, D3DRS_ZWRITEENABLE, &rs_zw);
                grs(self, D3DRS_ALPHATESTENABLE, &rs_at);
                grs(self, D3DRS_FOGENABLE, &rs_fog);
            }
            logline("water combo[%d]: old_ps=%p old_vs=%p tex=%p ab=%lu src=%lu dst=%lu zen=%lu zw=%lu at=%lu fog=%lu",
                g_seen_combo_n, old_ps, old_vs, curtex, rs_ab, rs_src, rs_dst, rs_zen, rs_zw, rs_at, rs_fog);
            g_seen_combo_n++;
        }
    }

    float ps_consts[32];
    float time = (float)((double)GetTickCount64() / 1000.0);
    ps_consts[0] = time;
    ps_consts[1] = g_wave_scale;
    ps_consts[2] = g_normal_strength;
    ps_consts[3] = g_wave_speed;
    ps_consts[4] = g_spec_strength;
    ps_consts[5] = g_spec_power;
    ps_consts[6] = g_fresnel_strength;
    ps_consts[7] = g_ripple_strength;
    float *cam = (float *)(g_camera_global_addr + 0x30);
    ps_consts[8] = cam[0];
    ps_consts[9] = cam[1];
    ps_consts[10] = cam[2];
    ps_consts[11] = g_alpha_scale;
    ps_consts[12] = g_sky_r;
    ps_consts[13] = g_sky_g;
    ps_consts[14] = g_sky_b;
    ps_consts[15] = 0.0f;
    ps_consts[16] = g_tint_r;
    ps_consts[17] = g_tint_g;
    ps_consts[18] = g_tint_b;
    ps_consts[19] = 0.0f;
    ps_consts[20] = g_detail_distance;
    ps_consts[21] = g_bright_distance;
    ps_consts[22] = 0.0f;
    ps_consts[23] = 0.0f;
    ps_consts[24] = g_spec_r;
    ps_consts[25] = g_spec_g;
    ps_consts[26] = g_spec_b;
    ps_consts[27] = 0.0f;
    ps_consts[28] = g_light_r;
    ps_consts[29] = g_light_g;
    ps_consts[30] = g_light_b;
    ps_consts[31] = 0.0f;
    g_set_vs(self, g_water_vs);
    g_set_ps(self, g_water_ps);
    g_set_ps_const(self, 28, ps_consts, 8);
    return 1;
}

static void maybe_end_water(void *self) {
    if (g_force_opaque) {
        void **dv = *(void ***)self;
        SetRenderStateFn srs = (SetRenderStateFn)dv[57];
        if (srs) {
            srs(self, D3DRS_ALPHABLENDENABLE, g_saved_ab);
            srs(self, D3DRS_SRCBLEND, g_saved_src);
            srs(self, D3DRS_DESTBLEND, g_saved_dst);
            srs(self, D3DRS_ALPHATESTENABLE, g_saved_at);
        }
        g_force_opaque = 0;
    }
    void *old_ps = InterlockedExchangePointer(&g_old_ps, NULL);
    void *old_vs = InterlockedExchangePointer(&g_old_vs, NULL);
    if (g_set_ps) g_set_ps(self, old_ps);
    if (g_set_vs) g_set_vs(self, old_vs);
}

static HRESULT WINAPI hook_drawprim(void *self, D3DPRIMITIVETYPE type, UINT startVertex, UINT primCount) {
    int ours = maybe_begin_water(self);
    HRESULT hr = g_orig_drawprim(self, type, startVertex, primCount);
    if (ours) maybe_end_water(self);
    return hr;
}

static HRESULT WINAPI hook_drawidx(void *self, D3DPRIMITIVETYPE type, INT baseVertexIndex, UINT minVertexIndex, UINT numVertices, UINT startIndex, UINT primCount) {
    int ours = maybe_begin_water(self);
    HRESULT hr = g_orig_drawidx(self, type, baseVertexIndex, minVertexIndex, numVertices, startIndex, primCount);
    if (ours) maybe_end_water(self);
    return hr;
}

static HRESULT WINAPI hook_drawprimup(void *self, D3DPRIMITIVETYPE type, UINT primCount, const void *vertexData, UINT stride) {
    int ours = maybe_begin_water(self);
    HRESULT hr = g_orig_drawprimup(self, type, primCount, vertexData, stride);
    if (ours) maybe_end_water(self);
    return hr;
}

static HRESULT WINAPI hook_drawidxup(void *self, D3DPRIMITIVETYPE type, UINT minVertexIndex, UINT numVertices, UINT primCount, const void *indexData, D3DFORMAT indexFormat, const void *vertexData, UINT vertexStride) {
    int ours = maybe_begin_water(self);
    HRESULT hr = g_orig_drawidxup(self, type, minVertexIndex, numVertices, primCount, indexData, indexFormat, vertexData, vertexStride);
    if (ours) maybe_end_water(self);
    return hr;
}

static int di_vtbl_index(void *self) {
    void **vt = self ? *(void ***)self : NULL;
    for (int i = 0; i < g_di_vtbl_count; i++) if (g_di_vtbls[i] == vt) return i;
    return -1;
}

static HRESULT WINAPI hook_getdevstate(void *self, DWORD cbData, void *data) {
    int idx = di_vtbl_index(self);
    HRESULT hr = idx >= 0 && g_di_orig_state[idx] ? g_di_orig_state[idx](self, cbData, data) : E_FAIL;
    if (SUCCEEDED(hr) && wfx_menu_open() && data) {
        if (cbData <= 64 && cbData >= 12) {
            LONG *st = (LONG *)data;
            int buttons = 0;
            unsigned char *bb = (unsigned char *)(st + 3);
            int nbtn = (int)cbData - 12; if (nbtn > 8) nbtn = 8; if (nbtn < 0) nbtn = 0;
            for (int i = 0; i < nbtn && i < 3; i++) if (bb[i] & 0x80) buttons |= (1 << i);
            int wheel = (int)(st[2] / 120);
            wfx_ui_feed_mouse((int)st[0], (int)st[1], wheel, buttons);
            memset(data, 0, cbData);
        } else if (cbData == 256) {
            memset(data, 0, cbData);
        }
    }
    return hr;
}

static HRESULT WINAPI hook_getdevdata(void *self, DWORD cbObjectData, void *data, DWORD *pdwInOut, DWORD flags) {
    int idx = di_vtbl_index(self);
    HRESULT hr = idx >= 0 && g_di_orig_data[idx] ? g_di_orig_data[idx](self, cbObjectData, data, pdwInOut, flags) : E_FAIL;
    if (SUCCEEDED(hr) && wfx_menu_open() && pdwInOut) *pdwInOut = 0;
    return hr;
}

static void patch_dinput_device(void *dev) {
    if (!dev || dev == (void *)-1) return;
    void **dt = *(void ***)dev;
    if (!dt) return;
    if (dt[9] == (void *)&hook_getdevstate) return;
    if (g_di_vtbl_count >= 8) return;
    int idx = g_di_vtbl_count;
    DWORD old;
    if (!VirtualProtect(&dt[9], sizeof(void *) * 2, PAGE_EXECUTE_READWRITE, &old)) return;
    g_di_vtbls[idx] = dt;
    g_di_orig_state[idx] = (DIGetDeviceStateFn)dt[9];
    g_di_orig_data[idx] = (DIGetDeviceDataFn)dt[10];
    dt[9] = (void *)&hook_getdevstate;
    dt[10] = (void *)&hook_getdevdata;
    VirtualProtect(&dt[9], sizeof(void *) * 2, old, &old);
    FlushInstructionCache(GetCurrentProcess(), &dt[9], sizeof(void *) * 2);
    g_di_vtbl_count++;
    if (!g_orig_getdevstate) g_orig_getdevstate = (GetDevStateFn)g_di_orig_state[idx];
    if (!g_orig_getdevdata) g_orig_getdevdata = (GetDevDataFn)g_di_orig_data[idx];
    logline("dinput device[%d] vtable patched obj=%p vtbl=%p", idx, dev, dt);
}

static HRESULT WINAPI hook_dicreatedevice(void *self, const void *rguid, void **out, void *unk) {
    HRESULT hr = g_orig_dicreatedevice ? g_orig_dicreatedevice(self, rguid, out, unk) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out) patch_dinput_device(*out);
    return hr;
}

static HRESULT WINAPI hook_dinputcreate(HINSTANCE hinst, DWORD ver, const void *riid, void **out, void *unk) {
    HRESULT hr = g_orig_dinputcreate ? g_orig_dinputcreate(hinst, ver, riid, out, unk) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out && !g_orig_dicreatedevice) {
        void **vt = *(void ***)*out;
        if (vt && vt[3] != (void *)&hook_dicreatedevice)
            patch_slot(vt, 3, (void *)&hook_dicreatedevice, (void **)&g_orig_dicreatedevice);
    }
    return hr;
}

static void release_refl(void) {
    if (g_refl_surf) { ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)g_refl_surf)[2]; if (rf) rf(g_refl_surf); g_refl_surf = NULL; }
    if (g_refl_tex) { ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)g_refl_tex)[2]; if (rf) rf(g_refl_tex); g_refl_tex = NULL; }
    g_refl_w = g_refl_h = 0;
}

static int capture_reflection(void *dev) {
    if (!g_get_rt || !g_create_tex || !g_stretch_rect) return 0;
    void *rt = NULL;
    if (FAILED(g_get_rt(dev, 0, &rt)) || !rt) return 0;
    GetDescFn gd = (GetDescFn)(*(void ***)rt)[12];
    D3DSURFACE_DESC desc; memset(&desc, 0, sizeof(desc));
    if (!gd || FAILED(gd(rt, &desc))) {
        ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)rt)[2]; if (rf) rf(rt);
        return 0;
    }
    UINT sw = (UINT)GetSystemMetrics(SM_CXSCREEN), sh = (UINT)GetSystemMetrics(SM_CYSCREEN);
    if (desc.Width != sw || desc.Height != sh) {
        ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)rt)[2]; if (rf) rf(rt);
        return 0;
    }
    if (!g_refl_tex || g_refl_w != desc.Width || g_refl_h != desc.Height || g_refl_fmt != desc.Format) {
        release_refl();
        g_refl_mips = 0;
        HRESULT hr = g_create_tex(dev, desc.Width, desc.Height, 0, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP, desc.Format, D3DPOOL_DEFAULT, &g_refl_tex, NULL);
        if (SUCCEEDED(hr) && g_refl_tex) {
            GetSurfaceLevelFn gsl = (GetSurfaceLevelFn)(*(void ***)g_refl_tex)[18];
            hr = gsl ? gsl(g_refl_tex, 0, &g_refl_surf) : E_FAIL;
            if (SUCCEEDED(hr) && g_refl_surf) g_refl_mips = 1;
            else { release_refl(); hr = E_FAIL; }
        }
        if (!g_refl_mips) {
            release_refl();
            hr = g_create_tex(dev, desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, desc.Format, D3DPOOL_DEFAULT, &g_refl_tex, NULL);
            if (SUCCEEDED(hr) && g_refl_tex) {
                GetSurfaceLevelFn gsl = (GetSurfaceLevelFn)(*(void ***)g_refl_tex)[18];
                hr = gsl ? gsl(g_refl_tex, 0, &g_refl_surf) : E_FAIL;
                if (FAILED(hr) || !g_refl_surf) release_refl();
            } else {
                if (!g_refl_fail_logged) { logline("refl texture create failed hr=0x%lx fmt=%lu %ux%u", (unsigned long)hr, (unsigned long)desc.Format, desc.Width, desc.Height); g_refl_fail_logged = 1; }
                g_refl_tex = NULL;
            }
        }
        if (g_refl_tex && g_refl_surf) {
            g_refl_w = desc.Width; g_refl_h = desc.Height; g_refl_fmt = desc.Format;
            if (g_set_samp) {
                g_set_samp(dev, 1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                g_set_samp(dev, 1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                g_set_samp(dev, 1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                g_set_samp(dev, 1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
                g_set_samp(dev, 1, D3DSAMP_MIPFILTER, g_refl_mips ? D3DTEXF_LINEAR : D3DTEXF_NONE);
            }
            logline("refl texture ready %ux%u fmt=%lu mips=%d", g_refl_w, g_refl_h, (unsigned long)g_refl_fmt, g_refl_mips);
        }
    }
    if (!g_refl_tex || !g_refl_surf) {
        ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)rt)[2]; if (rf) rf(rt);
        return 0;
    }
    g_stretch_rect(dev, rt, NULL, g_refl_surf, NULL, D3DTEXF_NONE);
    if (g_refl_mips) {
        HRESULT (WINAPI *genmip)(void *) = (HRESULT (WINAPI *)(void *))(*(void ***)g_refl_tex)[16];
        if (genmip) genmip(g_refl_tex);
    }
    ReleaseObjFn rf = (ReleaseObjFn)(*(void ***)rt)[2]; if (rf) rf(rt);
    return 1;
}

static void maybe_capture_before_player(void *self) {
    if (g_refl_frame_captured || !g_ped_pos_valid || !g_get_vs_const_hw) return;
    float wm[16];
    g_get_vs_const_hw(self, 4, wm, 4);
    float dx = wm[12] - g_ped_x, dy = wm[13] - g_ped_y, dz = wm[14] - g_ped_z;
    if (dx*dx + dy*dy + dz*dz < 4.0f) {
        if (capture_reflection(self)) {
            InterlockedExchange(&g_refl_frame_captured, 1);
            if (!g_refl_log_pre) { g_refl_log_pre = 1; logline("refl captured before player (world matrix near ped)"); }
        }
    }
}

static HRESULT WINAPI hook_endscene(void *self) {
    static unsigned frame_count;
    sync_water_tune();
    if ((++frame_count & 15) == 0) check_cfg_reload();
    if (wfx_menu_open() && g_set_game_cursor) {
        float mx, my; wfx_ui_get_mouse(&mx, &my);
        float pos[2] = { mx, my };
        g_set_game_cursor(pos);
    }
    if (wfx_menu_open()) {
        LONGLONG last = (LONGLONG)InterlockedCompareExchange64(&g_cursor_last_bound, 0, 0);
        LONGLONG now = (LONGLONG)GetTickCount64();
        wfx_ui_set_game_cursor(last && (now - last) < 150 ? 1 : 0);
    }
    wfx_ui_frame();
    InterlockedExchange(&g_refl_frame_captured, 0);
    return g_orig_endscene(self);
}

static HRESULT WINAPI hook_reset(void *self, D3DPRESENT_PARAMETERS *pp) {
    release_refl();
    wfx_ui_pre_reset();
    HRESULT hr = g_orig_reset(self, pp);
    if (SUCCEEDED(hr)) wfx_ui_post_reset();
    return hr;
}

typedef void *(WINAPI *Direct3DCreate9Fn)(UINT sdkver);
typedef HRESULT (WINAPI *CreateDeviceFn2)(void *self, UINT adapter, D3DDEVTYPE devtype, HWND hwnd, DWORD flags, D3DPRESENT_PARAMETERS *pp, void **device);
static Direct3DCreate9Fn g_orig_d3dcreate9;
static CreateDeviceFn2 g_orig_createdevice2;
static int g_device_ready;


static HRESULT WINAPI hook_createdevice2(void *self, UINT adapter, D3DDEVTYPE devtype, HWND hwnd, DWORD flags, D3DPRESENT_PARAMETERS *pp, void **device) {
    HRESULT hr = g_orig_createdevice2(self, adapter, devtype, hwnd, flags, pp, device);
    if (SUCCEEDED(hr) && device && *device) {
        g_dev = *device;
        if (!g_device_ready) { g_device_ready = 1; patch_device(g_dev); }
    }
    return hr;
}

static void * WINAPI hook_d3dcreate9(UINT sdkver) {
    void *obj = g_orig_d3dcreate9(sdkver);
    if (obj && !g_orig_createdevice2) {
        void **vt = *(void ***)obj;
        if (vt) patch_slot(vt, 16, (void *)&hook_createdevice2, (void **)&g_orig_createdevice2);
    }
    return obj;
}

static uintptr_t *g_d3d_iat_slot;

static int find_d3d_iat_slot(void) {
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(g_base + (uintptr_t)dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    IMAGE_DATA_DIRECTORY *imp = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(g_base + imp->VirtualAddress);
    for (; desc->Name; desc++) {
        const char *dll = (const char *)(g_base + desc->Name);
        if (_stricmp(dll, "d3d9.dll") != 0) continue;
        IMAGE_THUNK_DATA64 *orig = (IMAGE_THUNK_DATA64 *)(g_base + desc->OriginalFirstThunk);
        IMAGE_THUNK_DATA64 *iat = (IMAGE_THUNK_DATA64 *)(g_base + desc->FirstThunk);
        for (; orig && orig->u1.AddressOfData; orig++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL64(orig->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(g_base + orig->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, "Direct3DCreate9") == 0) {
                g_d3d_iat_slot = (uintptr_t *)&iat->u1.Function;
                return 1;
            }
        }
    }
    return 0;
}

static int find_dinput_iat_slot(void) {
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(g_base + (uintptr_t)dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    IMAGE_DATA_DIRECTORY *imp = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(g_base + imp->VirtualAddress);
    for (; desc->Name; desc++) {
        const char *dll = (const char *)(g_base + desc->Name);
        if (_stricmp(dll, "dinput8.dll") != 0) continue;
        IMAGE_THUNK_DATA64 *orig = (IMAGE_THUNK_DATA64 *)(g_base + desc->OriginalFirstThunk);
        IMAGE_THUNK_DATA64 *iat = (IMAGE_THUNK_DATA64 *)(g_base + desc->FirstThunk);
        for (; orig && orig->u1.AddressOfData; orig++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL64(orig->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(g_base + orig->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, "DirectInput8Create") == 0) {
                g_dinput_iat_slot = (uintptr_t *)&iat->u1.Function;
                return 1;
            }
        }
    }
    return 0;
}

static void patch_slot(void **vtbl, int slot, void *newfn, void **oldfn) {
    DWORD old, tmp;
    VirtualProtect(&vtbl[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
    if (oldfn) *oldfn = vtbl[slot];
    vtbl[slot] = newfn;
    VirtualProtect(&vtbl[slot], sizeof(void *), old, &tmp);
}

static void patch_device(void *dev) {
    void **vtbl = *(void ***)dev;
    if (!vtbl) return;
    g_dev = dev;
    g_get_texture = (GetTextureFn)vtbl[64];
    g_get_ps = (GetShaderFn)vtbl[108];
    g_get_vs = (GetShaderFn)vtbl[93];
    g_set_ps = (SetShaderFn)vtbl[107];
    g_set_vs = (SetShaderFn)vtbl[92];
    g_set_ps_const = (SetConstFn)vtbl[109];
    g_get_ps_const = (GetConstFn)vtbl[110];
    g_get_rt = (GetRenderTargetFn)vtbl[38];
    g_create_tex = (CreateTextureFn)vtbl[23];
    g_stretch_rect = (StretchRectFn)vtbl[34];
    g_set_tex2 = (SetTextureFn2)vtbl[65];
    g_set_samp = (SetSamplerStateFn)vtbl[69];
    g_set_vs_const_hw = (SetConstFn)vtbl[94];
    g_get_vs_const_hw = (GetConstFn)vtbl[95];
    patch_slot(vtbl, 81, (void *)&hook_drawprim, (void **)&g_orig_drawprim);
    patch_slot(vtbl, 82, (void *)&hook_drawidx, (void **)&g_orig_drawidx);
    patch_slot(vtbl, 83, (void *)&hook_drawprimup, (void **)&g_orig_drawprimup);
    patch_slot(vtbl, 84, (void *)&hook_drawidxup, (void **)&g_orig_drawidxup);
    CreatePSFn cps = (CreatePSFn)vtbl[106];
    CreateVSFn cvs = (CreateVSFn)vtbl[91];
    HRESULT hrps = E_FAIL, hrvs = E_FAIL;
    if (cps) hrps = cps(dev, (const DWORD *)g_water_ps_code, &g_water_ps);
    if (cvs) hrvs = cvs(dev, (const DWORD *)g_water_vs_code, &g_water_vs);
    logline("shaders ps_hr=0x%lx vs_hr=0x%lx ps=%p vs=%p", (unsigned long)hrps, (unsigned long)hrvs, g_water_ps, g_water_vs);
    patch_slot(vtbl, 42, (void *)&hook_endscene, (void **)&g_orig_endscene);
    patch_slot(vtbl, 16, (void *)&hook_reset, (void **)&g_orig_reset);
    D3DDEVICE_CREATION_PARAMETERS cp;
    memset(&cp, 0, sizeof(cp));
    HRESULT cphr = ((GetCreationParamsFn)vtbl[9])(dev, &cp);
    logline("creation params hr=0x%lx hwnd=%p", (unsigned long)cphr, cp.hFocusWindow);
    if (SUCCEEDED(cphr) && cp.hFocusWindow) wfx_ui_init(cp.hFocusWindow, dev);
    InterlockedExchange(&g_patched, 1);
    logline("device patched dev=%p ps=%p vs=%p", dev, g_water_ps, g_water_vs);
}

static DWORD WINAPI init_thread(LPVOID arg) {
    (void)arg;
    int engine_done = 0;
    int d3d_hooked = 0;
    int dinput_hooked = 0;
    for (;;) {
        if (!engine_done) {
            void *engine = g_engine_global_addr ? *(void **)g_engine_global_addr : NULL;
            if (engine) {
                void **slot = (void **)((uintptr_t)engine + 0xf0);
                DWORD oldp;
                if (VirtualProtect(slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &oldp)) {
                    g_orig_setstate = (EngineSetStateFn)*slot;
                    *slot = (void *)&hook_setstate;
                    VirtualProtect(slot, sizeof(void *), oldp, &oldp);
                    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void *));
                    logline("engine setstate patched engine=%p orig=%p", engine, g_orig_setstate);
                    engine_done = 1;
                }
            }
        }
        if (!d3d_hooked) {
            if (!g_d3d_iat_slot) find_d3d_iat_slot();
            if (g_d3d_iat_slot) {
                uintptr_t cur = *g_d3d_iat_slot;
                HMODULE h9 = GetModuleHandleA("d3d9.dll");
                int plausible = 0;
                if (h9 && cur) {
                    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)h9;
                    IMAGE_NT_HEADERS64 *n = (IMAGE_NT_HEADERS64 *)((char *)h9 + d->e_lfanew);
                    if (cur >= (uintptr_t)h9 && cur < (uintptr_t)h9 + n->OptionalHeader.SizeOfImage) plausible = 1;
                    else if (cur < (uintptr_t)g_base || cur >= (uintptr_t)g_base + 0x3000000ULL) plausible = 1;
                }
                if (plausible) {
                    DWORD old;
                    if (VirtualProtect(g_d3d_iat_slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
                        g_orig_d3dcreate9 = (Direct3DCreate9Fn)cur;
                        *g_d3d_iat_slot = (uintptr_t)&hook_d3dcreate9;
                        VirtualProtect(g_d3d_iat_slot, sizeof(void *), old, &old);
                        FlushInstructionCache(GetCurrentProcess(), g_d3d_iat_slot, sizeof(void *));
                        logline("d3d9 Direct3DCreate9 IAT hooked orig=%p", g_orig_d3dcreate9);
                    }
                    d3d_hooked = 1;
                }
            }
        }
        if (!dinput_hooked) {
            if (!g_dinput_iat_slot) find_dinput_iat_slot();
            if (g_dinput_iat_slot) {
                uintptr_t cur = *g_dinput_iat_slot;
                HMODULE h8 = GetModuleHandleA("dinput8.dll");
                int plausible = 0;
                if (h8 && cur) {
                    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)h8;
                    IMAGE_NT_HEADERS64 *n = (IMAGE_NT_HEADERS64 *)((char *)h8 + d->e_lfanew);
                    if (cur >= (uintptr_t)h8 && cur < (uintptr_t)h8 + n->OptionalHeader.SizeOfImage) plausible = 1;
                    else if (cur < (uintptr_t)g_base || cur >= (uintptr_t)g_base + 0x3000000ULL) plausible = 1;
                }
                if (plausible) {
                    DWORD old;
                    if (VirtualProtect(g_dinput_iat_slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
                        g_orig_dinputcreate = (DirectInput8CreateFn)cur;
                        *g_dinput_iat_slot = (uintptr_t)&hook_dinputcreate;
                        VirtualProtect(g_dinput_iat_slot, sizeof(void *), old, &old);
                        FlushInstructionCache(GetCurrentProcess(), g_dinput_iat_slot, sizeof(void *));
                        logline("dinput8 DirectInput8Create IAT hooked orig=%p", g_orig_dinputcreate);
                    }
                    dinput_hooked = 1;
                }
            }
        }
        if (engine_done && d3d_hooked && dinput_hooked) break;
        Sleep(25);
    }
    return 0;
}



__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx) {
    g_base = ctx->base;
    if (!GetModuleFileNameA(NULL, g_plugins_dir, MAX_PATH)) return;
    char *slash = strrchr(g_plugins_dir, '\\'); if (slash) *slash = 0;
    snprintf(g_cfg_path, sizeof(g_cfg_path), "%s\\plugins\\waterfx.cfg", g_plugins_dir);
    snprintf(g_log_path, sizeof(g_log_path), "%s\\plugins\\waterfx.log", g_plugins_dir);
    if (!resolve_addresses()) {
        logline("waterfx address resolve failed");
        return;
    }
    load_cfg();
    if (!install_new_tuning()) {
        logline("waterfx hook install failed");
        return;
    }
    logline("waterfx resolved engine=%llx camera=%llx raster=%llx/%llx/%llx/%llx ped=%llx",
            (unsigned long long)g_engine_global_addr, (unsigned long long)g_camera_global_addr,
            (unsigned long long)g_water_raster_addr[0], (unsigned long long)g_water_raster_addr[1],
            (unsigned long long)g_water_raster_addr[2], (unsigned long long)g_water_raster_addr[3],
            (unsigned long long)g_find_ped_addr);
    logline("waterfx init ok");
    HANDLE th = CreateThread(NULL, 0, init_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
