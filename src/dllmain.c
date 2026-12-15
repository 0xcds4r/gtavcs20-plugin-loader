#include <windows.h>
#include <stdarg.h>
#include <stdio.h>

static HMODULE g_self;
static char g_plugins_dir[MAX_PATH];
static char g_log_path[MAX_PATH];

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

static void load_plugins(void)
{
    init_paths();
    log_line("=== VCS plugin loader === dir=%s", g_plugins_dir);

    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*.dll", g_plugins_dir);

    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        log_line("no plugins found");
        return;
    }

    int count = 0;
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

        count++;
        typedef void (*InitFn)(void);
        InitFn init = (InitFn)GetProcAddress(mod, "VCSPLUGIN_Init");
        if (init) {
            log_line("  calling VCSPLUGIN_Init");
            init();
        }
        log_line("  loaded OK");
    } while (FindNextFileA(find, &fd));

    FindClose(find);
    log_line("=== done: %d plugin(s) loaded ===", count);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
        load_plugins();
    }
    return TRUE;
}
