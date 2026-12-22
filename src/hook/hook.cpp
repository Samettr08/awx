#define AWX_BUILD_DLL
#include "hook_api.h"
#include "mks_api.h"

#include <tlhelp32.h>
#include <cwchar>

static HMODULE g_hSelf = nullptr;
static HANDLE  g_hHostThread = nullptr;

typedef int  (AWX_CALL* FnStartMod)(void);
typedef void (AWX_CALL* FnStopMod)(void);
typedef void (AWX_CALL* FnRefreshMod)(void);

static bool IsModuleLoadedInPid(DWORD pid, const wchar_t* modName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, modName) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

static DWORD FindExplorerPid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool IsInsideExplorer() {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t* base = wcsrchr(exePath, L'\\');
    base = base ? (base + 1) : exePath;
    return _wcsicmp(base, L"explorer.exe") == 0;
}

static DWORD WINAPI AwxHostThread(LPVOID) {
    AwxLog(L"HOOK", L"AwxHostThread started inside explorer.exe");

    // Reset stale shutdown event if any
    HANDLE hShut = OpenEventW(EVENT_MODIFY_STATE, FALSE, AWX_SHUTDOWN_EVENT_NAME);
    if (hShut) {
        ResetEvent(hShut);
        CloseHandle(hShut);
    }

    wchar_t baseDir[MAX_PATH] = {};
    AwxGetModuleBaseDir(baseDir, MAX_PATH);

    auto loadSibling = [&](const wchar_t* name) -> HMODULE {
        wchar_t path[MAX_PATH] = {};
        _snwprintf(path, MAX_PATH, L"%s\\%s", baseDir, name);
        HMODULE h = LoadLibraryW(path);
        if (!h) h = LoadLibraryW(name);
        return h;
    };

    HMODULE hWinva = loadSibling(L"winva.dll");
    HMODULE hWin   = loadSibling(L"win.dll");
    HMODULE hKks   = loadSibling(L"kks.dll");

    auto startGlass   = hWinva ? reinterpret_cast<FnStartMod>(GetProcAddress(hWinva, "AwxStartGlassEngine")) : nullptr;
    auto stopGlass    = hWinva ? reinterpret_cast<FnStopMod>(GetProcAddress(hWinva, "AwxStopGlassEngine")) : nullptr;
    auto refreshGlass = hWinva ? reinterpret_cast<FnRefreshMod>(GetProcAddress(hWinva, "AwxRefreshGlassEngine")) : nullptr;

    auto startTaskbar   = hWin ? reinterpret_cast<FnStartMod>(GetProcAddress(hWin, "AwxStartTaskbarMod")) : nullptr;
    auto stopTaskbar    = hWin ? reinterpret_cast<FnStopMod>(GetProcAddress(hWin, "AwxStopTaskbarMod")) : nullptr;
    auto refreshTaskbar = hWin ? reinterpret_cast<FnRefreshMod>(GetProcAddress(hWin, "AwxRefreshTaskbar")) : nullptr;

    auto startIsland   = hKks ? reinterpret_cast<FnStartMod>(GetProcAddress(hKks, "AwxStartIsland")) : nullptr;
    auto stopIsland    = hKks ? reinterpret_cast<FnStopMod>(GetProcAddress(hKks, "AwxStopIsland")) : nullptr;
    auto refreshIsland = hKks ? reinterpret_cast<FnRefreshMod>(GetProcAddress(hKks, "AwxRefreshIsland")) : nullptr;

    if (startGlass) startGlass();
    if (startTaskbar) startTaskbar();
    if (startIsland) startIsland();

    while (!AwxIsShutdownRequested()) {
        if (AwxConsumeRefresh()) {
            AwxLog(L"HOOK", L"Config refresh triggered");
            if (refreshGlass) refreshGlass();
            if (refreshTaskbar) refreshTaskbar();
            if (refreshIsland) refreshIsland();
        }
        Sleep(250);
    }

    AwxLog(L"HOOK", L"Shutdown requested, unloading modules...");
    if (stopIsland) stopIsland();
    if (stopTaskbar) stopTaskbar();
    if (stopGlass) stopGlass();

    if (hKks) FreeLibrary(hKks);
    if (hWin) FreeLibrary(hWin);
    if (hWinva) FreeLibrary(hWinva);

    AwxLog(L"HOOK", L"All modules unloaded cleanly");
    FreeLibraryAndExitThread(g_hSelf, 0);
    return 0;
}

AWX_API int AWX_CALL AwxInjectProcess(uint32_t pid, const wchar_t* dllPath) {
    if (pid == 0 || !dllPath) return AWX_HOOK_ERR_NO_TARGET;

    const wchar_t* baseName = wcsrchr(dllPath, L'\\');
    baseName = baseName ? (baseName + 1) : dllPath;
    if (IsModuleLoadedInPid(pid, baseName)) {
        return AWX_HOOK_ALREADY_LOADED;
    }

    HANDLE hProc = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
        FALSE, pid);
    if (!hProc) return AWX_HOOK_ERR_OPEN_PROC;

    size_t bytes = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    void* remoteMem = VirtualAllocEx(hProc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteMem) {
        CloseHandle(hProc);
        return AWX_HOOK_ERR_ALLOC;
    }

    if (!WriteProcessMemory(hProc, remoteMem, dllPath, bytes, nullptr)) {
        VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return AWX_HOOK_ERR_WRITE;
    }

    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    auto pLoadLibraryW = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hK32, "LoadLibraryW"));
    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLibraryW, remoteMem, 0, nullptr);
    if (!hThread) {
        VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return AWX_HOOK_ERR_THREAD;
    }

    WaitForSingleObject(hThread, 5000);
    CloseHandle(hThread);
    VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(hProc);
    return AWX_HOOK_OK;
}

AWX_API int AWX_CALL AwxInjectExplorer(const wchar_t* baseDir) {
    DWORD pid = FindExplorerPid();
    if (pid == 0) return AWX_HOOK_ERR_NO_TARGET;

    wchar_t hookPath[MAX_PATH] = {};
    if (baseDir && baseDir[0]) {
        _snwprintf(hookPath, MAX_PATH, L"%s\\hook.dll", baseDir);
    } else {
        AwxGetModuleBaseDir(hookPath, MAX_PATH);
        wcsncat(hookPath, L"\\hook.dll", MAX_PATH - wcslen(hookPath) - 1);
    }

    int res = AwxInjectProcess(pid, hookPath);
    if (res == AWX_HOOK_ALREADY_LOADED) {
        AwxSignalRefresh();
        return AWX_HOOK_OK;
    }
    return res;
}

AWX_API int AWX_CALL AwxIsExplorerInjected(void) {
    DWORD pid = FindExplorerPid();
    if (pid == 0) return 0;
    return IsModuleLoadedInPid(pid, L"hook.dll") ? 1 : 0;
}

AWX_API void AWX_CALL AwxEjectAll(void) {
    AwxSignalShutdown();
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        if (IsInsideExplorer()) {
            g_hHostThread = CreateThread(nullptr, 0, AwxHostThread, nullptr, 0, nullptr);
        }
    }
    return TRUE;
}
