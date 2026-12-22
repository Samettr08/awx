#define AWX_BUILD_DLL
#include "winva_api.h"
#include "mks_api.h"

#include <dwmapi.h>
#include <atomic>

// Undocumented Win10/11 SetWindowCompositionAttribute
enum AWX_ACCENT_STATE {
    AWX_ACCENT_DISABLED                   = 0,
    AWX_ACCENT_ENABLE_GRADIENT            = 1,
    AWX_ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    AWX_ACCENT_ENABLE_BLURBEHIND          = 3,
    AWX_ACCENT_ENABLE_ACRYLICBLURBEHIND   = 4
};

struct AWX_ACCENT_POLICY {
    int AccentState;
    int AccentFlags;
    int GradientColor;
    int AnimationId;
};

struct AWX_WINDOWCOMPOSITIONATTRIBDATA {
    int    Attrib;
    PVOID  pvData;
    SIZE_T cbData;
};

typedef BOOL (WINAPI* FnSetWindowCompositionAttribute)(HWND, AWX_WINDOWCOMPOSITIONATTRIBDATA*);

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

static FnSetWindowCompositionAttribute g_pSetWCA = nullptr;
static std::atomic<bool> g_running{false};
static HANDLE g_hThread = nullptr;
static DWORD  g_threadId = 0;
static HWINEVENTHOOK g_hHook = nullptr;
static AwxConfig g_cfg{};

static void ResolveWCA() {
    if (!g_pSetWCA) {
        HMODULE hUser = GetModuleHandleW(L"user32.dll");
        if (hUser) {
            g_pSetWCA = reinterpret_cast<FnSetWindowCompositionAttribute>(
                reinterpret_cast<void*>(GetProcAddress(hUser, "SetWindowCompositionAttribute")));
        }
    }
}

AWX_API void AWX_CALL AwxApplyGlassToWindow(HWND hwnd, int mode, uint32_t tintRgba) {
    if (!hwnd || !IsWindow(hwnd)) return;
    ResolveWCA();

    if (g_pSetWCA) {
        AWX_ACCENT_POLICY policy{};
        if (mode == AWX_GLASS_OFF) {
            policy.AccentState = AWX_ACCENT_DISABLED;
        } else if (mode == AWX_GLASS_FROSTED) {
            policy.AccentState = AWX_ACCENT_ENABLE_ACRYLICBLURBEHIND;
            policy.AccentFlags = 2;
            policy.GradientColor = static_cast<int>(tintRgba);
        } else if (mode == AWX_GLASS_LIQUID) {
            policy.AccentState = AWX_ACCENT_ENABLE_ACRYLICBLURBEHIND;
            policy.AccentFlags = 0x20 | 0x40 | 0x80 | 0x100;
            policy.GradientColor = static_cast<int>(tintRgba);
        } else {
            policy.AccentState = AWX_ACCENT_ENABLE_BLURBEHIND;
            policy.AccentFlags = 2;
            policy.GradientColor = static_cast<int>(tintRgba);
        }

        AWX_WINDOWCOMPOSITIONATTRIBDATA data{};
        data.Attrib = 19; // WCA_ACCENT_POLICY
        data.pvData = &policy;
        data.cbData = sizeof(policy);
        g_pSetWCA(hwnd, &data);
    }

    // Windows 11 DWM backdrop (silently ignored on Win10)
    int backdrop = 1; // DWMSBT_NONE
    if (mode == AWX_GLASS_FROSTED) backdrop = 3; // TransientWindow (Acrylic)
    else if (mode == AWX_GLASS_LIQUID) backdrop = 4; // TabbedWindow (Mica Alt / Liquid)
    else if (mode == AWX_GLASS_MICA) backdrop = 2; // MainWindow (Mica)
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));

    if (mode == AWX_GLASS_LIQUID) {
        COLORREF rim = RGB(96, 175, 255);
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &rim, sizeof(rim));
    }
}

static bool IsTargetAppWindow(HWND hwnd) {
    if (!IsWindowVisible(hwnd)) return false;
    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;
    return (style & WS_CAPTION) != 0;
}

AWX_API void AWX_CALL AwxApplyWindowMods(HWND hwnd, const AwxConfig* cfg) {
    if (!hwnd || !cfg || !IsWindow(hwnd)) return;

    wchar_t cls[128] = {};
    GetClassNameW(hwnd, cls, 127);

    // Context menu / popup blur (#32768, DropDown)
    if (cfg->mod_context_blur &&
        (wcscmp(cls, L"#32768") == 0 || wcsstr(cls, L"Popup") != nullptr)) {
        AwxApplyGlassToWindow(hwnd, cfg->glass_mode ? cfg->glass_mode : AWX_GLASS_FROSTED, cfg->glass_tint_rgba);
        return;
    }

    // Start menu / Search glass
    if (cfg->mod_start_glass &&
        (wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
         wcsstr(cls, L"Start") != nullptr)) {
        AwxApplyGlassToWindow(hwnd, cfg->glass_mode ? cfg->glass_mode : AWX_GLASS_LIQUID, cfg->glass_tint_rgba);
        return;
    }

    if (!IsTargetAppWindow(hwnd)) return;

    if (cfg->mod_dark_titlebar) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }

    if (cfg->mod_rounded_windows) {
        int corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    }

    if (cfg->mod_liquid_glass && cfg->glass_mode != AWX_GLASS_OFF) {
        AwxApplyGlassToWindow(hwnd, cfg->glass_mode, cfg->glass_tint_rgba);
    }
}

static BOOL CALLBACK EnumApplyProc(HWND hwnd, LPARAM) {
    AwxApplyWindowMods(hwnd, &g_cfg);
    return TRUE;
}

static void CALLBACK WinEventProc(
    HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || !hwnd) return;
    if (event == EVENT_OBJECT_SHOW || event == EVENT_SYSTEM_FOREGROUND) {
        AwxApplyWindowMods(hwnd, &g_cfg);
    }
}

static DWORD WINAPI GlassThread(LPVOID) {
    AwxLoadConfig(&g_cfg);
    EnumWindows(EnumApplyProc, 0);

    g_hHook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_OBJECT_SHOW,
        nullptr, WinEventProc, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    MSG msg{};
    while (g_running.load() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_hHook) {
        UnhookWinEvent(g_hHook);
        g_hHook = nullptr;
    }
    return 0;
}

AWX_API int AWX_CALL AwxStartGlassEngine(void) {
    if (g_running.exchange(true)) return 1;
    AwxLog(L"WINVA", L"Starting Liquid/Frosted Glass DWM engine");
    g_hThread = CreateThread(nullptr, 0, GlassThread, nullptr, 0, &g_threadId);
    return g_hThread ? 1 : 0;
}

AWX_API void AWX_CALL AwxStopGlassEngine(void) {
    if (!g_running.exchange(false)) return;
    if (g_threadId) PostThreadMessageW(g_threadId, WM_QUIT, 0, 0);
    if (g_hThread) {
        WaitForSingleObject(g_hThread, 3000);
        CloseHandle(g_hThread);
        g_hThread = nullptr;
    }
    AwxLog(L"WINVA", L"Glass engine stopped");
}

AWX_API void AWX_CALL AwxRefreshGlassEngine(void) {
    AwxLoadConfig(&g_cfg);
    EnumWindows(EnumApplyProc, 0);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    return TRUE;
}
