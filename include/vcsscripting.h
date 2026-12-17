#pragma once
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "vcsmemory.h"

#ifndef VCS_SCRIPT_MAX_CUSTOM_OPCODES
#define VCS_SCRIPT_MAX_CUSTOM_OPCODES 128
#endif

#define VCS_SCRIPT_SPACE_SIZE 300000u
#define VCS_SCRIPT_CONTINUE 0
#define VCS_SCRIPT_YIELD 1

typedef struct VCSScript VCSScript;

typedef union VCSScriptVar {
    uint32_t u32;
    int32_t i32;
    float f32;
    uint16_t u16;
    int16_t i16;
    uint8_t u8;
    int8_t i8;
} VCSScriptVar;

typedef int (*VCSScriptOpcodeHandler)(VCSScript *script, uint16_t opcode, void *userdata);

#pragma pack(push, 8)
struct VCSScript {
    VCSScript *previous;              /* +0x00 */
    VCSScript *next;                  /* +0x08 */
    uint32_t id;                      /* +0x10 */
    uint32_t current_ip;              /* +0x14 offset into script space */
    uint32_t stack[16];               /* +0x18 */
    uint8_t local_storage[0x1A8];     /* +0x58 */
    uint32_t local_base;              /* +0x200 */
    uint32_t wake_time;               /* +0x204 */
    uint16_t sp;                      /* +0x208 */
    uint16_t logical_op;              /* +0x20A */
    uint8_t is_active;                /* +0x20C */
    uint8_t cond_result;              /* +0x20D */
    uint8_t flags_20e;                /* +0x20E */
    uint8_t flags_20f;                /* +0x20F */
    uint8_t not_flag;                 /* +0x210 */
    uint8_t flags_211;                /* +0x211 */
    uint8_t flags_212;                /* +0x212 */
    char name[8];                     /* +0x213 */
    uint8_t flags_21b;                /* +0x21B */
    uint8_t reserved_21c[4];          /* +0x21C */
};
#pragma pack(pop)

#if defined(__cplusplus)
static_assert(sizeof(VCSScript) == 0x220, "VCSScript layout mismatch");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(VCSScript) == 0x220, "VCSScript layout mismatch");
#endif

typedef int (__fastcall *VCS_ProcessOneCommandFn)(VCSScript *script);
typedef int (__fastcall *VCS_CollectParamsFn)(VCSScript *script, uint32_t *ip, int count, VCSScriptVar *out);
typedef void *(__fastcall *VCS_GetVarPtrFn)(VCSScript *script, uint32_t *ip);
typedef void (__fastcall *VCS_UpdateCompareFlagFn)(VCSScript *script, uint8_t result);
typedef VCSScript *(__fastcall *VCS_StartNewScriptFn)(uint32_t ip);

#if defined(__cplusplus)
static_assert(sizeof(VCSScriptVar) == 4, "VCSScriptVar must be 4 bytes");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(VCSScriptVar) == 4, "VCSScriptVar must be 4 bytes");
#endif

typedef struct VCSScriptOpcodeEntry {
    uint16_t opcode;
    uint16_t used;
    VCSScriptOpcodeHandler handler;
    void *userdata;
} VCSScriptOpcodeEntry;

typedef struct VCSScriptRuntime {
    uintptr_t base;
    uintptr_t scm_block_addr;
    uintptr_t process_cmd_addr;
    uintptr_t collect_params_addr;
    uintptr_t get_var_ptr_addr;
    uintptr_t update_compare_addr;
    uintptr_t start_new_addr;
    VCS_ProcessOneCommandFn orig_process_cmd;
    VCS_CollectParamsFn collect_params;
    VCS_GetVarPtrFn get_var_ptr;
    VCS_UpdateCompareFlagFn update_compare;
    VCS_StartNewScriptFn start_new;
    int initialized;
    VCSScriptOpcodeEntry opcodes[VCS_SCRIPT_MAX_CUSTOM_OPCODES];
    int opcode_count;
} VCSScriptRuntime;

static VCSScriptRuntime g_vcs_script_rt;

static inline VCSScriptOpcodeEntry *vcs_script_find_opcode(uint16_t opcode)
{
    for (int i = 0; i < g_vcs_script_rt.opcode_count; i++) {
        VCSScriptOpcodeEntry *e = &g_vcs_script_rt.opcodes[i];
        if (e->used && e->opcode == opcode) return e;
    }
    return NULL;
}

static int __fastcall vcs_script_hook_process_one(VCSScript *script)
{
    if (!script) return g_vcs_script_rt.orig_process_cmd ? g_vcs_script_rt.orig_process_cmd(script) : -1;
    uint8_t *space = (uint8_t *)vcs_read_u64(g_vcs_script_rt.scm_block_addr);
    uint32_t ip = script->current_ip;
    if (!space || !vcs_memory_readable((uintptr_t)space + ip, 2))
        return g_vcs_script_rt.orig_process_cmd ? g_vcs_script_rt.orig_process_cmd(script) : -1;
    uint16_t raw = (uint16_t)(space[ip] | ((uint16_t)space[ip + 1] << 8));
    uint16_t opcode = raw & 0x7FFF;
    VCSScriptOpcodeEntry *entry = vcs_script_find_opcode(opcode);
    if (!entry || !entry->handler)
        return g_vcs_script_rt.orig_process_cmd ? g_vcs_script_rt.orig_process_cmd(script) : -1;
    script->current_ip = ip + 2;
    script->not_flag = (raw & 0x8000) ? 1 : 0;
    return entry->handler(script, opcode, entry->userdata);
}

static inline int vcs_script_init(uintptr_t base)
{
    if (g_vcs_script_rt.initialized) return 1;
    memset(&g_vcs_script_rt, 0, sizeof(g_vcs_script_rt));
    g_vcs_script_rt.base = base;

    static const char *SIG_SCM_BLOCK =
        "48 8B 85 00 01 00 00 8B 00 48 8B 0D ?? ?? ?? ?? 0F B6 04 01 88 45 04";
    static const char *SIG_PROCESS_BODY =
        "81 7D 24 F2 04 00 00 75 17 8B 55 24 48 8B 8D E0 01 00 00";
    static const char *SIG_PROCESS_PROLOGUE =
        "48 89 4C 24 08 55 57 48 81 EC E8 01 00 00 48 8D 6C 24 20";
    static const char *SIG_COLLECT_BODY =
        "0F B7 85 00 01 00 00 66 89 85 C0 00 00 00 0F B7 85 00 01 00 00 "
        "66 FF C8 66 89 85 00 01 00 00";
    static const char *SIG_GETVAR_BODY =
        "0F B6 45 04 3D E6 00 00 00 0F 8C";
    static const char *SIG_COMPARE_BODY =
        "0F B6 80 10 02 00 00 85 C0 74 2E 0F B6 85 F8 00 00 00";
    static const char *SIG_START_BODY =
        "48 8B 05 ?? ?? ?? ?? 48 89 45 08 E8 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
        "48 8B 4D 08 E8 ?? ?? ?? ?? 48 8B 45 08 8B 0D";

    uintptr_t hit = 0;
    if (!vcs_find_pattern_image(base, SIG_SCM_BLOCK, &hit)) return 0;
    g_vcs_script_rt.scm_block_addr = vcs_resolve_rip32(hit + 9, 7, 3);
    if (!g_vcs_script_rt.scm_block_addr || !vcs_memory_readable(g_vcs_script_rt.scm_block_addr, 8)) return 0;

    if (!vcs_find_pattern_image(base, SIG_PROCESS_BODY, &hit)) return 0;
    g_vcs_script_rt.process_cmd_addr = vcs_find_function_start(base, hit);
    if (!g_vcs_script_rt.process_cmd_addr) g_vcs_script_rt.process_cmd_addr = hit;

    if (!vcs_find_pattern_image(base, SIG_COLLECT_BODY, &hit)) return 0;
    g_vcs_script_rt.collect_params_addr = vcs_find_function_start(base, hit);
    if (!g_vcs_script_rt.collect_params_addr) return 0;

    if (!vcs_find_pattern_image(base, SIG_GETVAR_BODY, &hit)) return 0;
    g_vcs_script_rt.get_var_ptr_addr = vcs_find_function_start(base, hit);
    if (!g_vcs_script_rt.get_var_ptr_addr) return 0;

    if (!vcs_find_pattern_image(base, SIG_COMPARE_BODY, &hit)) return 0;
    g_vcs_script_rt.update_compare_addr = vcs_find_function_start(base, hit);
    if (!g_vcs_script_rt.update_compare_addr) return 0;

    if (!vcs_find_pattern_image(base, SIG_START_BODY, &hit)) return 0;
    g_vcs_script_rt.start_new_addr = vcs_find_function_start(base, hit);
    if (!g_vcs_script_rt.start_new_addr) return 0;

    g_vcs_script_rt.collect_params = (VCS_CollectParamsFn)g_vcs_script_rt.collect_params_addr;
    g_vcs_script_rt.get_var_ptr = (VCS_GetVarPtrFn)g_vcs_script_rt.get_var_ptr_addr;
    g_vcs_script_rt.update_compare = (VCS_UpdateCompareFlagFn)g_vcs_script_rt.update_compare_addr;
    g_vcs_script_rt.start_new = (VCS_StartNewScriptFn)g_vcs_script_rt.start_new_addr;

    void *tramp = NULL;
    if (!vcs_install_hook(base, g_vcs_script_rt.process_cmd_addr, SIG_PROCESS_PROLOGUE,
                          (void *)&vcs_script_hook_process_one, &tramp))
        return 0;
    g_vcs_script_rt.orig_process_cmd = (VCS_ProcessOneCommandFn)tramp;
    g_vcs_script_rt.initialized = 1;
    return 1;
}

static inline int vcs_script_is_initialized(void)
{
    return g_vcs_script_rt.initialized;
}

static inline int vcs_script_register_opcode(uint16_t opcode, VCSScriptOpcodeHandler handler, void *userdata)
{
    opcode &= 0x7FFF;
    VCSScriptOpcodeEntry *e = vcs_script_find_opcode(opcode);
    if (e) {
        e->handler = handler;
        e->userdata = userdata;
        e->used = handler ? 1 : 0;
        return 1;
    }
    if (!handler || g_vcs_script_rt.opcode_count >= VCS_SCRIPT_MAX_CUSTOM_OPCODES) return 0;
    e = &g_vcs_script_rt.opcodes[g_vcs_script_rt.opcode_count++];
    e->opcode = opcode;
    e->used = 1;
    e->handler = handler;
    e->userdata = userdata;
    return 1;
}

static inline int vcs_script_unregister_opcode(uint16_t opcode)
{
    opcode &= 0x7FFF;
    VCSScriptOpcodeEntry *e = vcs_script_find_opcode(opcode);
    if (!e) return 0;
    e->used = 0;
    e->handler = NULL;
    e->userdata = NULL;
    return 1;
}

static inline uint8_t *vcs_script_space(void)
{
    if (!g_vcs_script_rt.scm_block_addr) return NULL;
    return (uint8_t *)vcs_read_u64(g_vcs_script_rt.scm_block_addr);
}

static inline uint32_t vcs_script_space_size(void)
{
    return VCS_SCRIPT_SPACE_SIZE;
}

static inline const char *vcs_script_string(uint32_t offset)
{
    uint8_t *space = vcs_script_space();
    if (!space || offset >= VCS_SCRIPT_SPACE_SIZE) return NULL;
    if (!vcs_memory_readable((uintptr_t)space + offset, 1)) return NULL;
    return (const char *)(space + offset);
}

static inline int vcs_script_collect_params(VCSScript *script, int count, VCSScriptVar *out)
{
    if (!script || count <= 0 || !out || !g_vcs_script_rt.collect_params) return 0;
    g_vcs_script_rt.collect_params(script, &script->current_ip, count, out);
    return 1;
}

static inline void *vcs_script_get_var_ptr(VCSScript *script)
{
    if (!script || !g_vcs_script_rt.get_var_ptr) return NULL;
    return g_vcs_script_rt.get_var_ptr(script, &script->current_ip);
}

static inline int vcs_script_store_params(VCSScript *script, int count, const VCSScriptVar *in)
{
    if (!script || count <= 0 || !in || !g_vcs_script_rt.get_var_ptr) return 0;
    for (int i = 0; i < count; i++) {
        void *dst = g_vcs_script_rt.get_var_ptr(script, &script->current_ip);
        if (!dst) return 0;
        memcpy(dst, &in[i], sizeof(uint32_t));
    }
    return 1;
}

static inline void vcs_script_update_compare_flag(VCSScript *script, int result)
{
    if (script && g_vcs_script_rt.update_compare)
        g_vcs_script_rt.update_compare(script, result ? 1 : 0);
}

static inline int vcs_script_not_flag(const VCSScript *script)
{
    return script && script->not_flag != 0;
}

static inline VCSScript *vcs_script_start_new(uint32_t ip)
{
    if (!g_vcs_script_rt.start_new || ip >= VCS_SCRIPT_SPACE_SIZE) return NULL;
    return g_vcs_script_rt.start_new(ip);
}
