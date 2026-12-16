#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../include/vcsplugin.h"
#include "../include/vcsmemory.h"

#define RVA_CAMERA_PROCESS     0xd8370ULL
#define RVA_RWCAMERA_GETFRAME  0x14cfa0ULL
#define RVA_CAMERA_GLOBAL      0xe57d30ULL
#define RVA_FIND_PLAYER_PED    0x10f980ULL
#define RVA_KEYSTATE_BASE      0xe67818ULL
#define EXPECTED_BINARY_HASH   0xdc7113d40747e2e1ULL

typedef void (__fastcall *CamProcessFn)(void *cam);
typedef void *(__fastcall *FindPedFn)(void);
typedef void *(__fastcall *GetFrameFn)(void *rwcam);
typedef struct { float x, y, z; } Vec3;

static CamProcessFn g_orig_cam;
static GetFrameFn g_orig_getframe;
static FindPedFn g_find_ped;
static uintptr_t g_base;
static char g_plugins_dir[MAX_PATH];
static char g_cfg_path[MAX_PATH];
static char g_log_path[MAX_PATH];

static float g_eye_height = 0.98f;
static float g_eye_forward = 0.12f;
static float g_head_x = 0.06f;
static float g_head_y = 0.05f;
static float g_head_z = 0.00f;
static int g_use_head_bone = 1;
static int g_enable = 1;
static int g_hide_ped = 0;
static DWORD g_last_cfg_check;
static int g_cfg_loaded;
static int g_prev_b;
static int g_prev_digit[4];
static float g_adjust_step = 0.01f;
static int g_logged_bone;

static void logline(const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf)-2, fmt, ap); va_end(ap);
    if (n < 0) return; if (n > (int)sizeof(buf)-2) n = (int)sizeof(buf)-2;
    buf[n++]='\n';
    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) { SetFilePointer(h,0,NULL,FILE_END); DWORD w; WriteFile(h,buf,n,&w,NULL); CloseHandle(h); }
}

static void load_cfg(void) {
    char buf[512];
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
        if (!strcmp(key, "eye_height")) g_eye_height = (float)atof(val);
        else if (!strcmp(key, "eye_forward")) g_eye_forward = (float)atof(val);
        else if (!strcmp(key, "head_x")) g_head_x = (float)atof(val);
        else if (!strcmp(key, "head_y")) g_head_y = (float)atof(val);
        else if (!strcmp(key, "head_z")) g_head_z = (float)atof(val);
        else if (!strcmp(key, "use_head_bone")) g_use_head_bone = atoi(val);
        else if (!strcmp(key, "enable")) { if (first) g_enable = atoi(val); }
        else if (!strcmp(key, "hide_ped")) g_hide_ped = atoi(val);
    }
}

static void save_cfg(void) {
    char buf[512];
    int n = snprintf(buf, sizeof(buf),
        "enable=%d\r\nuse_head_bone=%d\r\nhead_x=%.4f\r\nhead_y=%.4f\r\nhead_z=%.4f\r\neye_height=%.4f\r\neye_forward=%.4f\r\nhide_ped=%d\r\n",
        g_enable, g_use_head_bone, g_head_x, g_head_y, g_head_z, g_eye_height, g_eye_forward, g_hide_ped);
    if (n <= 0) return;
    HANDLE h = CreateFileA(g_cfg_path, GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, buf, (DWORD)n, &w, NULL); CloseHandle(h); }
}

static void __fastcall hook_cam(void *cam) {
    (void)cam;
    g_orig_cam(cam);

    int b_down = (*(volatile uint16_t *)(g_base + RVA_KEYSTATE_BASE + 0x56 * 2)) != 0;
    if (b_down && !g_prev_b) {
        g_enable = !g_enable;
        logline("toggle: enable=%d", g_enable);
    }
    g_prev_b = b_down;

    static const uint16_t digit_codes[4] = { '1', '2', '3', '4' };
    int changed = 0;
    for (int i = 0; i < 4; i++) {
        int down = (*(volatile uint16_t *)(g_base + RVA_KEYSTATE_BASE + digit_codes[i] * 2)) != 0;
        if (down && !g_prev_digit[i]) {
            if (i == 0) { g_head_x += g_adjust_step; changed = 1; }
            else if (i == 1) { g_head_x -= g_adjust_step; changed = 1; }
            else if (i == 2) { g_head_y += g_adjust_step; changed = 1; }
            else if (i == 3) { g_head_y -= g_adjust_step; changed = 1; }
            if (changed) { logline("tune: head_x=%.3f head_y=%.3f head_z=%.3f", g_head_x, g_head_y, g_head_z); save_cfg(); }
        }
        g_prev_digit[i] = down;
    }

    DWORD now = GetTickCount();
    if (now - g_last_cfg_check > 500) { g_last_cfg_check = now; load_cfg(); }
}

static int get_head_pos(void *ped, Vec3 *out) {
    uint8_t *pb = (uint8_t *)ped;
    const float *m = NULL;
    int idx_found = -1;
    if (g_use_head_bone) {
        void *clump = *(void **)(pb + 0x58);
        if (clump) {
            void *inc = *(void **)((uint8_t *)clump + 0x10);
            if (inc) {
                uint8_t *atomic = (uint8_t *)inc - 0x58;
                uint8_t *hier = *(uint8_t **)(atomic + 0x88);
                if (hier) {
                    int numNodes = *(int *)(hier + 4);
                    uint8_t *mats = *(uint8_t **)(hier + 8);
                    uint8_t *nodeInfo = *(uint8_t **)(hier + 0x18);
                    if (numNodes > 0 && numNodes < 128 && mats && nodeInfo) {
                        for (int i = 0; i < numNodes; i++) {
                            int id = *(int *)(nodeInfo + i * 0x18);
                            if (id == 5) { idx_found = i; break; }
                        }
                        if (idx_found >= 0)
                            m = (const float *)(mats + idx_found * 0x40);
                    }
                }
            }
        }
    }
    if (m) {
        Vec3 pos = { m[12], m[13], m[14] };
        Vec3 right = { m[0], m[1], m[2] };
        Vec3 up = { m[4], m[5], m[6] };
        Vec3 at = { m[8], m[9], m[10] };
        out->x = pos.x + right.x*g_head_x + up.x*g_head_y + at.x*g_head_z;
        out->y = pos.y + right.y*g_head_x + up.y*g_head_y + at.y*g_head_z;
        out->z = pos.z + right.z*g_head_x + up.z*g_head_y + at.z*g_head_z;
        if (!g_logged_bone) {
            g_logged_bone = 1;
            logline("head bone idx=%d pos=(%.2f,%.2f,%.2f) -> eye=(%.2f,%.2f,%.2f)", idx_found, pos.x,pos.y,pos.z, out->x,out->y,out->z);
        }
        return 1;
    }
    Vec3 ped_pos, ped_fwd;
    memcpy(&ped_pos, pb + 0x38, sizeof(Vec3));
    memcpy(&ped_fwd, pb + 0x18, sizeof(Vec3));
    out->x = ped_pos.x + ped_fwd.x * g_eye_forward;
    out->y = ped_pos.y + ped_fwd.y * g_eye_forward;
    out->z = ped_pos.z + g_eye_height;
    if (!g_logged_bone) {
        g_logged_bone = 1;
        logline("head bone not found, fallback offset");
    }
    return 0;
}

static void *__fastcall hook_getframe(void *rwcam) {
    if (g_enable && g_find_ped) {
        void *ped = g_find_ped();
        if (ped) {
            uint8_t *cb = (uint8_t *)(g_base + RVA_CAMERA_GLOBAL);
            Vec3 head;
            if (get_head_pos(ped, &head))
                memcpy(cb + 0x30, &head, sizeof(Vec3));
            if (g_hide_ped) {
                uint32_t *flags = (uint32_t *)((uint8_t *)ped + 0x60);
                *flags &= ~0x40000u;
            }
        }
    }
    return g_orig_getframe(rwcam);
}

static void *make_trampoline(uintptr_t target, const unsigned char *expected, int len, void *hookfn) {
    if (memcmp((const void*)target, expected, len) != 0) { logline("prologue mismatch at %llx", (unsigned long long)target); return NULL; }
    void *tramp = NULL;
    for (int i = 1; i < 0x800 && !tramp; i++) {
        uintptr_t cand = (g_base - (uintptr_t)i * 0x100000) & ~0xffffULL;
        void *p = VirtualAlloc((void*)cand, 0x1000, MEM_COMMIT|MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { tramp = p; break; }
        cand = (g_base + (uintptr_t)i * 0x100000) & ~0xffffULL;
        p = VirtualAlloc((void*)cand, 0x1000, MEM_COMMIT|MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { tramp = p; break; }
    }
    if (!tramp) return NULL;
    unsigned char *t = (unsigned char*)tramp;
    memcpy(t, (const void*)target, len);
    t[len]=0xFF; t[len+1]=0x25; *(uint32_t*)(t+len+2)=0; *(uint64_t*)(t+len+6)=target+len;
    unsigned char *relay = t + 0x60;
    relay[0]=0xFF; relay[1]=0x25; *(uint32_t*)(relay+2)=0; *(uint64_t*)(relay+6)=(uintptr_t)hookfn;
    DWORD old;
    if (!VirtualProtect((void*)target, 16, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    unsigned char *p = (unsigned char*)target;
    p[0]=0xE9; *(int32_t*)(p+1) = (int32_t)((uintptr_t)relay - (target+5));
    for (int i=5;i<len;i++) p[i]=0x90;
    VirtualProtect((void*)target, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)target, 16);
    return tramp;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx) {
    g_base = ctx->base;
    if (!GetModuleFileNameA(NULL, g_plugins_dir, MAX_PATH)) return;
    char *slash = strrchr(g_plugins_dir, '\\'); if (slash) *slash = 0;
    snprintf(g_cfg_path, sizeof(g_cfg_path), "%s\\plugins\\firstperson.cfg", g_plugins_dir);
    snprintf(g_log_path, sizeof(g_log_path), "%s\\plugins\\firstperson.log", g_plugins_dir);
    if (ctx->binary_hash != EXPECTED_BINARY_HASH) return;
    g_find_ped = (FindPedFn)(g_base + RVA_FIND_PLAYER_PED);
    load_cfg();
    unsigned char exp1[5] = {0x4c,0x8b,0xdc,0x55,0x53};
    void *tr1 = make_trampoline(g_base + RVA_CAMERA_PROCESS, exp1, 5, (void*)&hook_cam);
    if (tr1) g_orig_cam = (CamProcessFn)tr1;
    unsigned char exp2[5] = {0x48,0x8b,0x41,0x08,0xc3};
    void *tr2 = make_trampoline(g_base + RVA_RWCAMERA_GETFRAME, exp2, 5, (void*)&hook_getframe);
    if (tr2) g_orig_getframe = (GetFrameFn)tr2;
    logline("firstperson hooks: tr1=%p tr2=%p head_bone=%d", tr1, tr2, g_use_head_bone);
}
