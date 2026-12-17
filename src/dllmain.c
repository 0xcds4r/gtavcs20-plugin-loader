#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include "../include/vcsplugin.h"

static HMODULE g_self;
static char g_plugins_dir[MAX_PATH];
static char g_log_path[MAX_PATH];
static VCSPLUGIN_Context g_ctx;

typedef struct {
    DWORD dwSignature;
    DWORD dwStrucVersion;
    DWORD dwFileVersionMS;
    DWORD dwFileVersionLS;
    DWORD dwProductVersionMS;
    DWORD dwProductVersionLS;
    DWORD dwFileFlagsMask;
    DWORD dwFileFlags;
    DWORD dwFileOS;
    DWORD dwFileType;
    DWORD dwFileSubtype;
    DWORD dwFileDateMS;
    DWORD dwFileDateLS;
} FIXED_FILE_INFO;

static void log_line(const char *fmt, ...)
{
    char msg[1024];
    SYSTEMTIME st;
    va_list ap;
    int hdr;
    int n;

    if (!g_log_path[0])
        return;

    GetLocalTime(&st);
    hdr = snprintf(msg, sizeof(msg), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
                   (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                   (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                   (unsigned)st.wMilliseconds);
    if (hdr < 0)
        return;
    if (hdr > (int)sizeof(msg) - 4)
        hdr = (int)sizeof(msg) - 4;

    va_start(ap, fmt);
    n = vsnprintf(msg + hdr, sizeof(msg) - (size_t)hdr - 2, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    int maxn = (int)sizeof(msg) - hdr - 2;
    if (n > maxn)
        n = maxn;
    n += hdr;
    msg[n++] = '\r';
    msg[n++] = '\n';

    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        DWORD written;
        WriteFile(h, msg, (DWORD)n, &written, NULL);
        CloseHandle(h);
    }
}

static void reset_log_file(void)
{
    if (!g_log_path[0]) return;
    HANDLE h = CreateFileA(g_log_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

static uint64_t hash_file(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;

    uint64_t hash = 14695981039346656037ULL;
    BYTE buf[8192];
    DWORD n;
    while (ReadFile(h, buf, sizeof(buf), &n, NULL) && n > 0) {
        for (DWORD i = 0; i < n; i++) {
            hash ^= buf[i];
            hash *= 1099511628211ULL;
        }
    }
    CloseHandle(h);
    return hash;
}

static void query_file_version(const char *path, uint32_t *ms, uint32_t *ls)
{
    typedef DWORD (WINAPI *GetSizeFn)(LPCSTR, LPDWORD);
    typedef BOOL (WINAPI *GetInfoFn)(LPCSTR, DWORD, DWORD, LPVOID);
    typedef BOOL (WINAPI *QueryFn)(LPCVOID, LPCSTR, LPVOID *, PUINT);

    *ms = 0;
    *ls = 0;

    HMODULE ver = LoadLibraryA("version.dll");
    if (!ver)
        return;

    GetSizeFn get_size = (GetSizeFn)(void *)GetProcAddress(ver, "GetFileVersionInfoSizeA");
    GetInfoFn get_info = (GetInfoFn)(void *)GetProcAddress(ver, "GetFileVersionInfoA");
    QueryFn query = (QueryFn)(void *)GetProcAddress(ver, "VerQueryValueA");
    if (get_size && get_info && query) {
        DWORD handle = 0;
        DWORD size = get_size(path, &handle);
        if (size > 0) {
            BYTE *buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, size);
            if (buf && get_info(path, 0, size, buf)) {
                FIXED_FILE_INFO *info = NULL;
                UINT len = 0;
                if (query(buf, "\\", (LPVOID *)&info, &len) && info && len >= sizeof(FIXED_FILE_INFO)) {
                    *ms = info->dwFileVersionMS;
                    *ls = info->dwFileVersionLS;
                }
            }
            if (buf)
                HeapFree(GetProcessHeap(), 0, buf);
        }
    }
    FreeLibrary(ver);
}

static void init_paths(void)
{
    char self_path[MAX_PATH];
    DWORD len = GetModuleFileNameA(g_self, self_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return;

    char *slash = strrchr(self_path, '\\');
    if (!slash)
        return;
    *slash = '\0';

    snprintf(g_plugins_dir, sizeof(g_plugins_dir), "%s\\plugins", self_path);
    snprintf(g_log_path, sizeof(g_log_path), "%s\\loader.log", g_plugins_dir);
    CreateDirectoryA(g_plugins_dir, NULL);
}

static void init_context(void)
{
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.api_version = VCSPLUGIN_API_VERSION;
    g_ctx.struct_size = (uint32_t)sizeof(g_ctx);
    g_ctx.module = GetModuleHandleA(NULL);
    g_ctx.base = (uintptr_t)g_ctx.module;

    if (g_ctx.base) {
        const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)g_ctx.base;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            const IMAGE_NT_HEADERS64 *nt =
                (const IMAGE_NT_HEADERS64 *)(g_ctx.base + (uintptr_t)dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE)
                g_ctx.image_size = nt->OptionalHeader.SizeOfImage;
        }
    }

    char exe_path[MAX_PATH];
    if (GetModuleFileNameA(NULL, exe_path, MAX_PATH) > 0) {
        g_ctx.binary_hash = hash_file(exe_path);
        query_file_version(exe_path, &g_ctx.file_version_ms, &g_ctx.file_version_ls);
    }
}

typedef struct PeSection {
    uint32_t va;
    uint32_t vsize;
    uint32_t raw;
    uint32_t rsize;
} PeSection;

static int pe_rva_to_offset(const uint8_t *view, size_t size, const PeSection *secs, int nsecs,
                            uint32_t rva, size_t len, size_t *off_out)
{
    for (int i = 0; i < nsecs; i++) {
        const PeSection *s = &secs[i];
        if (rva < s->va) continue;
        uint32_t rel = rva - s->va;
        if (rel > s->rsize || len > (size_t)(s->rsize - rel)) continue;
        size_t off = (size_t)s->raw + rel;
        if (off > size || len > size - off) continue;
        *off_out = off;
        return 1;
    }
    (void)view;
    return 0;
}

static int file_exports_vcsplugin_init(const char *path)
{
    int found = 0;
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER fsize;
    if (!GetFileSizeEx(file, &fsize) || fsize.QuadPart < 0x40 || fsize.QuadPart > (LONGLONG)0x40000000) {
        CloseHandle(file);
        return 0;
    }
    size_t size = (size_t)fsize.QuadPart;
    HANDLE map = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!map) { CloseHandle(file); return 0; }
    const uint8_t *view = (const uint8_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    if (!view) { CloseHandle(map); CloseHandle(file); return 0; }

    uint16_t dos_magic = 0;
    memcpy(&dos_magic, view, sizeof(dos_magic));
    uint32_t pe_off = 0;
    if (dos_magic != IMAGE_DOS_SIGNATURE || size < 0x40) goto done;
    memcpy(&pe_off, view + 0x3C, 4);
    if (pe_off > size || size - pe_off < 0x18) goto done;

    uint32_t nt_sig = 0;
    memcpy(&nt_sig, view + pe_off, 4);
    if (nt_sig != IMAGE_NT_SIGNATURE) goto done;
    uint16_t magic = 0, nsecs = 0, opt_size = 0;
    memcpy(&magic, view + pe_off + 0x18, 2);
    memcpy(&nsecs, view + pe_off + 6, 2);
    memcpy(&opt_size, view + pe_off + 20, 2);
    if (magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nsecs == 0 || nsecs > 96 || opt_size < 0x78) goto done;
    if (pe_off + 0x18 + 0x70 + 8 > size) goto done;

    uint32_t export_rva = 0, export_size = 0;
    memcpy(&export_rva, view + pe_off + 0x18 + 0x70, 4);
    memcpy(&export_size, view + pe_off + 0x18 + 0x74, 4);
    if (!export_rva || export_size < sizeof(IMAGE_EXPORT_DIRECTORY)) goto done;

    size_t sec_off = (size_t)pe_off + 24 + (size_t)opt_size;
    if (sec_off > size || (size_t)nsecs * 40 > size - sec_off) goto done;
    PeSection secs[96];
    for (int i = 0; i < nsecs; i++) {
        const uint8_t *sh = view + sec_off + (size_t)i * 40;
        memcpy(&secs[i].vsize, sh + 8, 4);
        memcpy(&secs[i].va, sh + 12, 4);
        memcpy(&secs[i].rsize, sh + 16, 4);
        memcpy(&secs[i].raw, sh + 20, 4);
    }

    size_t exp_off = 0;
    if (!pe_rva_to_offset(view, size, secs, nsecs, export_rva, sizeof(IMAGE_EXPORT_DIRECTORY), &exp_off))
        goto done;
    IMAGE_EXPORT_DIRECTORY exp;
    memcpy(&exp, view + exp_off, sizeof(exp));
    if (exp.NumberOfNames == 0 || exp.NumberOfNames >= 4096) goto done;
    size_t names_off = 0;
    if (!pe_rva_to_offset(view, size, secs, nsecs, exp.AddressOfNames, (size_t)exp.NumberOfNames * 4, &names_off))
        goto done;
    static const char needle[] = "VCSPLUGIN_Init";
    for (uint32_t i = 0; i < exp.NumberOfNames && !found; i++) {
        uint32_t name_rva = 0;
        memcpy(&name_rva, view + names_off + (size_t)i * 4, 4);
        size_t name_off = 0;
        if (!pe_rva_to_offset(view, size, secs, nsecs, name_rva, sizeof(needle), &name_off))
            continue;
        if (memcmp(view + name_off, needle, sizeof(needle)) == 0) found = 1;
    }

done:
    UnmapViewOfFile(view);
    CloseHandle(map);
    CloseHandle(file);
    return found;
}

static void module_range(HMODULE mod, uintptr_t *base, size_t *size)
{
    uintptr_t m = (uintptr_t)mod;
    *base = m;
    *size = 0;
    if (!m || !vcs_memory_readable(m, sizeof(IMAGE_DOS_HEADER))) return;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)m;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    uintptr_t nt_addr = m + (uintptr_t)dos->e_lfanew;
    if (!vcs_memory_readable(nt_addr, sizeof(IMAGE_NT_HEADERS64))) return;
    const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)nt_addr;
    if (nt->Signature == IMAGE_NT_SIGNATURE)
        *size = nt->OptionalHeader.SizeOfImage;
}

static jmp_buf g_init_jmp;
static volatile LONG g_init_guard;
static DWORD g_init_exc_code;
static uintptr_t g_init_exc_addr;
static ULONG_PTR g_init_exc_fault;

static LONG CALLBACK init_veh_handler(PEXCEPTION_POINTERS ep)
{
    if (!g_init_guard || !ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_STACK_OVERFLOW:
        break;
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }
    g_init_exc_code = code;
    g_init_exc_addr = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    g_init_exc_fault = (ep->ExceptionRecord->NumberParameters >= 2)
        ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    InterlockedExchange(&g_init_guard, 0);
    longjmp(g_init_jmp, 1);
}

typedef int (__cdecl *VcsPluginInitFn)(const VCSPLUGIN_Context *);

static int run_plugin_init(VcsPluginInitFn init, uintptr_t mbase, size_t msize)
{
    g_init_exc_code = 0;
    g_init_exc_addr = 0;
    g_init_exc_fault = 0;
    if (setjmp(g_init_jmp) == 0) {
        log_line("  calling VCSPLUGIN_Init");
        InterlockedExchange(&g_init_guard, 1);
        int result = init(&g_ctx);
        InterlockedExchange(&g_init_guard, 0);
        if (result) return 1;
        log_line("  VCSPLUGIN_Init returned failure (0)");
        return 0;
    }
    uintptr_t off = (g_init_exc_addr >= mbase && g_init_exc_addr < mbase + msize)
        ? (g_init_exc_addr - mbase) : 0;
    log_line("  CRASHED in VCSPLUGIN_Init: code=0x%08lx at 0x%llx (module+0x%llx) fault=0x%llx",
             (unsigned long)g_init_exc_code,
             (unsigned long long)g_init_exc_addr,
             (unsigned long long)off,
             (unsigned long long)g_init_exc_fault);
    return 0;
}

typedef struct PluginEntry {
    char name[MAX_PATH];
    char full[MAX_PATH];
} PluginEntry;

#define MAX_PLUGINS 256

static int plugin_entry_cmp(const void *a, const void *b)
{
    return strcmp(((const PluginEntry *)a)->name, ((const PluginEntry *)b)->name);
}

static int collect_plugins(PluginEntry *list, int max_list, int *dlls_seen)
{
    char pattern[MAX_PATH + 16];
    snprintf(pattern, sizeof(pattern), "%s\\*.dll", g_plugins_dir);
    *dlls_seen = 0;
    int count = 0;
    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        (*dlls_seen)++;
        char full[MAX_PATH + 16];
        snprintf(full, sizeof(full), "%s\\%s", g_plugins_dir, fd.cFileName);
        if (!file_exports_vcsplugin_init(full)) {
            log_line("skipping %s (no VCSPLUGIN_Init export)", fd.cFileName);
            continue;
        }
        if (count < max_list) {
            strncpy(list[count].name, fd.cFileName, sizeof(list[count].name) - 1);
            list[count].name[sizeof(list[count].name) - 1] = '\0';
            strncpy(list[count].full, full, sizeof(list[count].full) - 1);
            list[count].full[sizeof(list[count].full) - 1] = '\0';
            count++;
        } else {
            log_line("skipping %s (plugin limit %d reached)", fd.cFileName, max_list);
        }
    } while (FindNextFileA(find, &fd));
    FindClose(find);
    if (count > 1) qsort(list, (size_t)count, sizeof(list[0]), plugin_entry_cmp);
    return count;
}

static void load_plugins(void)
{
    reset_log_file();
    init_paths();
    init_context();

    log_line("=== VCS plugin loader (API v%u) ===", (unsigned)VCSPLUGIN_API_VERSION);
    log_line("dir=%s", g_plugins_dir);
    log_line("game base=0x%llx size=0x%llx hash=0x%016llx version=%u.%u.%u.%u",
             (unsigned long long)g_ctx.base,
             (unsigned long long)g_ctx.image_size,
             (unsigned long long)g_ctx.binary_hash,
             (unsigned)(g_ctx.file_version_ms >> 16),
             (unsigned)(g_ctx.file_version_ms & 0xffff),
             (unsigned)(g_ctx.file_version_ls >> 16),
             (unsigned)(g_ctx.file_version_ls & 0xffff));

    PluginEntry plugins[MAX_PLUGINS];
    int dlls_seen = 0;
    int plugin_count = collect_plugins(plugins, MAX_PLUGINS, &dlls_seen);
    g_ctx.mods_total = (uint32_t)plugin_count;
    g_ctx.mods_loaded = 0;
    if (plugin_count == 0) {
        log_line("no plugins found (dlls scanned: %d)", dlls_seen);
        return;
    }

    AddVectoredExceptionHandler(1, init_veh_handler);

    for (int i = 0; i < plugin_count; i++) {
        log_line("loading %s", plugins[i].name);
        HMODULE mod = LoadLibraryA(plugins[i].full);
        if (!mod) {
            log_line("  FAILED: LoadLibrary error %lu", (unsigned long)GetLastError());
            continue;
        }

        uintptr_t mbase = 0;
        size_t msize = 0;
        module_range(mod, &mbase, &msize);
        log_line("  module base=0x%llx size=0x%llx", (unsigned long long)mbase, (unsigned long long)msize);

        VcsPluginInitFn init = (VcsPluginInitFn)(void *)GetProcAddress(mod, "VCSPLUGIN_Init");
        if (!init) {
            log_line("  skipped: missing VCSPLUGIN_Init export");
            continue;
        }

        int ok = run_plugin_init(init, mbase, msize);
        if (ok) {
            g_ctx.mods_loaded++;
            log_line("  loaded OK");
        } else {
            log_line("  NOT loaded");
        }
    }

    log_line("=== done: %u / %u plugin(s) loaded ===",
             (unsigned)g_ctx.mods_loaded, (unsigned)g_ctx.mods_total);
}

static volatile LONG g_dllmain_done;

static DWORD WINAPI loader_thread(LPVOID arg)
{
    (void)arg;
    while (InterlockedCompareExchange(&g_dllmain_done, 1, 1) == 0)
        Sleep(0);
    load_plugins();
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
        g_dllmain_done = 0;
        HANDLE th = CreateThread(NULL, 0, loader_thread, NULL, 0, NULL);
        if (th) CloseHandle(th);
        InterlockedExchange(&g_dllmain_done, 1);
    }
    return TRUE;
}
