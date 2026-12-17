#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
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
    va_list ap;
    int n;

    if (!g_log_path[0])
        return;

    va_start(ap, fmt);
    n = vsnprintf(msg, sizeof(msg) - 2, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n > (int)sizeof(msg) - 2)
        n = (int)sizeof(msg) - 2;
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

static uint32_t count_plugin_dlls(void)
{
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*.dll", g_plugins_dir);

    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE)
        return 0;

    uint32_t total = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            total++;
    } while (FindNextFileA(find, &fd));
    FindClose(find);
    return total;
}

static void load_plugins(void)
{
    init_paths();
    init_context();
    g_ctx.mods_total = count_plugin_dlls();
    g_ctx.mods_loaded = 0;

    log_line("=== VCS plugin loader (API v%u) === dir=%s",
             (unsigned)VCSPLUGIN_API_VERSION, g_plugins_dir);
    log_line("game base=0x%llx size=0x%llx hash=0x%016llx version=%u.%u.%u.%u",
             (unsigned long long)g_ctx.base,
             (unsigned long long)g_ctx.image_size,
             (unsigned long long)g_ctx.binary_hash,
             (unsigned)(g_ctx.file_version_ms >> 16),
             (unsigned)(g_ctx.file_version_ms & 0xffff),
             (unsigned)(g_ctx.file_version_ls >> 16),
             (unsigned)(g_ctx.file_version_ls & 0xffff));

    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*.dll", g_plugins_dir);

    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        log_line("no plugins found");
        return;
    }

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;

        char full[MAX_PATH];
        snprintf(full, sizeof(full), "%s\\%s", g_plugins_dir, fd.cFileName);

        log_line("loading %s", fd.cFileName);
        HMODULE mod = LoadLibraryA(full);
        if (!mod) {
            log_line("  FAILED: LoadLibrary error %lu", (unsigned long)GetLastError());
            continue;
        }

        g_ctx.mods_loaded++;
        typedef void (*InitFn)(const VCSPLUGIN_Context *);
        InitFn init = (InitFn)GetProcAddress(mod, "VCSPLUGIN_Init");
        if (init) {
            log_line("  calling VCSPLUGIN_Init");
            init(&g_ctx);
        }
        log_line("  loaded OK");
    } while (FindNextFileA(find, &fd));

    FindClose(find);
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
