#define AWX_BUILD_DLL
#include "mks_api.h"

#include <shlobj.h>
#include <cstdio>
#include <string>

static HMODULE g_hModule = nullptr;
static CRITICAL_SECTION g_logCs;
static volatile LONG g_csInit = 0;

static void EnsureLogCs() {
    if (InterlockedCompareExchange(&g_csInit, 1, 0) == 0) {
        InitializeCriticalSection(&g_logCs);
    }
}

static void EnsureDataDir() {
    CreateDirectoryW(AWX_DATA_DIR, nullptr);
}

static void GetActiveConfigPath(wchar_t* outPath, DWORD maxChars) {
    // If portable config.ini exists next to mks.dll, prefer it; otherwise ProgramData
    wchar_t modDir[MAX_PATH] = {};
    AwxGetModuleBaseDir(modDir, MAX_PATH);
    wchar_t portableCfg[MAX_PATH] = {};
    _snwprintf(portableCfg, MAX_PATH, L"%s\\config.ini", modDir);
    DWORD attr = GetFileAttributesW(portableCfg);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        wcsncpy(outPath, portableCfg, maxChars - 1);
        outPath[maxChars - 1] = L'\0';
        return;
    }
    EnsureDataDir();
    wcsncpy(outPath, AWX_CONFIG_FILE, maxChars - 1);
    outPath[maxChars - 1] = L'\0';
}

AWX_API void AWX_CALL AwxGetModuleBaseDir(wchar_t* outBuf, uint32_t maxChars) {
    if (!outBuf || maxChars == 0) return;
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_hModule, path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (slash) *slash = L'\0';
    wcsncpy(outBuf, path, maxChars - 1);
    outBuf[maxChars - 1] = L'\0';
}

AWX_API int AWX_CALL AwxLoadConfig(AwxConfig* outCfg) {
    if (!outCfg) return 0;
    awx_config_set_defaults(outCfg);

    wchar_t cfgPath[MAX_PATH] = {};
    GetActiveConfigPath(cfgPath, MAX_PATH);

    HANDLE hFile = CreateFileW(cfgPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        AwxSaveConfig(outCfg);
        return 1;
    }

    DWORD sz = GetFileSize(hFile, nullptr);
    if (sz == INVALID_FILE_SIZE || sz == 0 || sz > 65536) {
        CloseHandle(hFile);
        AwxSaveConfig(outCfg);
        return 1;
    }

    std::string buf(sz + 1, '\0');
    DWORD readBytes = 0;
    if (ReadFile(hFile, buf.data(), sz, &readBytes, nullptr)) {
        buf[readBytes] = '\0';
        awx_config_parse_string(buf.c_str(), outCfg);
    }
    CloseHandle(hFile);
    return 1;
}

AWX_API int AWX_CALL AwxSaveConfig(const AwxConfig* inCfg) {
    if (!inCfg) return 0;
    wchar_t cfgPath[MAX_PATH] = {};
    if (inCfg->portable_mode) {
        wchar_t modDir[MAX_PATH] = {};
        AwxGetModuleBaseDir(modDir, MAX_PATH);
        _snwprintf(cfgPath, MAX_PATH, L"%s\\config.ini", modDir);
    } else {
        EnsureDataDir();
        wcsncpy(cfgPath, AWX_CONFIG_FILE, MAX_PATH - 1);
    }

    std::string data = awx_config_serialize(inCfg);
    HANDLE hFile = CreateFileW(cfgPath, GENERIC_WRITE, FILE_SHARE_READ,
                               nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        // Fallback to ProgramData if Program Files / dir is read-only
        EnsureDataDir();
        hFile = CreateFileW(AWX_CONFIG_FILE, GENERIC_WRITE, FILE_SHARE_READ,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return 0;
    }

    DWORD written = 0;
    WriteFile(hFile, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(hFile);
    return 1;
}

AWX_API void AWX_CALL AwxLog(const wchar_t* tag, const wchar_t* msg) {
    EnsureLogCs();
    EnterCriticalSection(&g_logCs);
    EnsureDataDir();

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t line[1024] = {};
    _snwprintf(line, 1023, L"[%02d:%02d:%02d] [%s] %s\r\n",
               st.wHour, st.wMinute, st.wSecond,
               tag ? tag : L"AWX", msg ? msg : L"");

    HANDLE hFile = CreateFileW(AWX_LOG_FILE, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, line, -1, nullptr, 0, nullptr, nullptr);
        if (utf8Len > 1) {
            std::string utf8(utf8Len - 1, '\0');
            WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8.data(), utf8Len - 1, nullptr, nullptr);
            DWORD written = 0;
            WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        }
        CloseHandle(hFile);
    }
    LeaveCriticalSection(&g_logCs);
}

AWX_API void AWX_CALL AwxSignalShutdown(void) {
    HANDLE hEv = CreateEventW(nullptr, TRUE, FALSE, AWX_SHUTDOWN_EVENT_NAME);
    if (!hEv) hEv = OpenEventW(EVENT_MODIFY_STATE, FALSE, AWX_SHUTDOWN_EVENT_NAME);
    if (hEv) {
        SetEvent(hEv);
        CloseHandle(hEv);
    }
}

AWX_API int AWX_CALL AwxIsShutdownRequested(void) {
    HANDLE hEv = OpenEventW(SYNCHRONIZE, FALSE, AWX_SHUTDOWN_EVENT_NAME);
    if (!hEv) return 0;
    DWORD res = WaitForSingleObject(hEv, 0);
    CloseHandle(hEv);
    return res == WAIT_OBJECT_0 ? 1 : 0;
}

AWX_API void AWX_CALL AwxSignalRefresh(void) {
    HANDLE hEv = CreateEventW(nullptr, TRUE, FALSE, AWX_REFRESH_EVENT_NAME);
    if (!hEv) hEv = OpenEventW(EVENT_MODIFY_STATE, FALSE, AWX_REFRESH_EVENT_NAME);
    if (hEv) {
        SetEvent(hEv);
        CloseHandle(hEv);
    }
}

AWX_API int AWX_CALL AwxConsumeRefresh(void) {
    HANDLE hEv = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, AWX_REFRESH_EVENT_NAME);
    if (!hEv) return 0;
    DWORD res = WaitForSingleObject(hEv, 0);
    if (res == WAIT_OBJECT_0) {
        ResetEvent(hEv);
        CloseHandle(hEv);
        return 1;
    }
    CloseHandle(hEv);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}
