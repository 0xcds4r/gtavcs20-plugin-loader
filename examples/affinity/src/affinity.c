#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vcsplugin.h"

static char g_log_path[MAX_PATH];

static void logline(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        DWORD w;
        WriteFile(h, buf, (DWORD)n, &w, NULL);
        CloseHandle(h);
    }
}

static void reset_affinity_full(void)
{
    DWORD_PTR proc = 0, sys = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) {
        logline("GetProcessAffinityMask failed (err=%lu)", (unsigned long)GetLastError());
        return;
    }
    if (proc != sys) {
        if (SetProcessAffinityMask(GetCurrentProcess(), sys))
            logline("affinity mask %llx -> %llx", (unsigned long long)proc, (unsigned long long)sys);
        else
            logline("failed to set affinity mask %llx -> %llx (err=%lu)",
                    (unsigned long long)proc, (unsigned long long)sys, (unsigned long)GetLastError());
    } else {
        logline("affinity mask already full %llx", (unsigned long long)sys);
    }
}

static void boost_process(void)
{
    DWORD cur = GetPriorityClass(GetCurrentProcess());
    if (!cur) return;
    if (cur < HIGH_PRIORITY_CLASS) {
        if (SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS))
            logline("process priority class %lu -> %lu", (unsigned long)cur, (unsigned long)HIGH_PRIORITY_CLASS);
        else
            logline("failed to set process priority class (err=%lu)", (unsigned long)GetLastError());
    }
}

static void boost_threads(void)
{
    DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te;
    memset(&te, 0, sizeof(te));
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            if (te.th32ThreadID == GetCurrentThreadId()) continue;
            HANDLE th = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, FALSE, te.th32ThreadID);
            if (!th) continue;
            int cur = GetThreadPriority(th);
            if (cur != THREAD_PRIORITY_ERROR_RETURN && cur < THREAD_PRIORITY_HIGHEST) {
                if (SetThreadPriority(th, THREAD_PRIORITY_HIGHEST))
                    logline("thread %lu priority %d -> %d", (unsigned long)te.th32ThreadID, cur, THREAD_PRIORITY_HIGHEST);
                else
                    logline("thread %lu set priority failed (err=%lu)", (unsigned long)te.th32ThreadID, (unsigned long)GetLastError());
            }
            CloseHandle(th);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

static DWORD WINAPI boost_once(LPVOID arg)
{
    (void)arg;
    Sleep(1000);
    boost_process();
    boost_threads();
    logline("one-shot boost complete");
    return 0;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    (void)ctx;
    char plugin_dir[MAX_PATH] = {0};
    HMODULE hm = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&VCSPLUGIN_Init, &hm);
    GetModuleFileNameA(hm, plugin_dir, MAX_PATH);
    char *slash = strrchr(plugin_dir, '\\');
    if (slash) *slash = 0;
    snprintf(g_log_path, sizeof(g_log_path), "%s\\affinity.log", plugin_dir);
    logline("affinity init process_class=%lu thread_priority=%d",
            (unsigned long)GetPriorityClass(GetCurrentProcess()), THREAD_PRIORITY_HIGHEST);
    reset_affinity_full();
    boost_process();
    HANDLE th = CreateThread(NULL, 0, boost_once, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
