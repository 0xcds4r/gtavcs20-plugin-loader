#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vcsplugin.h"
#include "vcsplugin_util.h"

static VCSPluginFiles g_files;

static void reset_affinity_full(void)
{
    DWORD_PTR proc = 0, sys = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) {
        vcs_plugin_log(g_files.log_path, "GetProcessAffinityMask failed (err=%lu)", (unsigned long)GetLastError());
        return;
    }
    if (proc != sys) {
        if (SetProcessAffinityMask(GetCurrentProcess(), sys))
            vcs_plugin_log(g_files.log_path, "affinity mask %llx -> %llx", (unsigned long long)proc, (unsigned long long)sys);
        else
            vcs_plugin_log(g_files.log_path, "failed to set affinity mask %llx -> %llx (err=%lu)",
                    (unsigned long long)proc, (unsigned long long)sys, (unsigned long)GetLastError());
    } else {
        vcs_plugin_log(g_files.log_path, "affinity mask already full %llx", (unsigned long long)sys);
    }
}

static void boost_process(void)
{
    DWORD cur = GetPriorityClass(GetCurrentProcess());
    if (!cur) return;
    if (cur < HIGH_PRIORITY_CLASS) {
        if (SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS))
            vcs_plugin_log(g_files.log_path, "process priority class %lu -> %lu", (unsigned long)cur, (unsigned long)HIGH_PRIORITY_CLASS);
        else
            vcs_plugin_log(g_files.log_path, "failed to set process priority class (err=%lu)", (unsigned long)GetLastError());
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
                    vcs_plugin_log(g_files.log_path, "thread %lu priority %d -> %d", (unsigned long)te.th32ThreadID, cur, THREAD_PRIORITY_HIGHEST);
                else
                    vcs_plugin_log(g_files.log_path, "thread %lu set priority failed (err=%lu)", (unsigned long)te.th32ThreadID, (unsigned long)GetLastError());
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
    vcs_plugin_log(g_files.log_path, "one-shot boost complete");
    return 0;
}

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    (void)ctx;
    if (!vcs_plugin_files_init(&g_files, (const void *)&VCSPLUGIN_Init, "affinity")) return;
    vcs_plugin_log(g_files.log_path, "affinity init process_class=%lu thread_priority=%d",
            (unsigned long)GetPriorityClass(GetCurrentProcess()), THREAD_PRIORITY_HIGHEST);
    reset_affinity_full();
    boost_process();
    HANDLE th = CreateThread(NULL, 0, boost_once, NULL, 0, NULL);
    if (th) CloseHandle(th);
}
