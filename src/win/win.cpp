#define AWX_BUILD_DLL
#include "win_api.h"
#include "mks_api.h"
#include "winva_api.h"

#include <atomic>
#include <vector>

static std::atomic<bool> g_running{false};
static HANDLE g_hThread = nullptr;
static AwxConfig g_cfg{};

static void ApplyToTray(HWND hwnd, const AwxConfig& cfg, bool restore) {
    if (!hwnd || !IsWindow(hwnd)) return;

    if (restore) {
        AwxApplyGlassToWindow(hwnd, AWX_GLASS_OFF, 0);
        SetWindowRgn(hwnd, nullptr, TRUE);
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        }
        return;
    }

    // 1. Frosted / Liquid glass on taskbar
    if (cfg.mod_frosted_taskbar) {
        int mode = cfg.glass_mode ? cfg.glass_mode : AWX_GLASS_FROSTED;
        AwxApplyGlassToWindow(hwnd, mode, cfg.glass_tint_rgba);
    } else {
        AwxApplyGlassToWindow(hwnd, AWX_GLASS_OFF, 0);
    }

    // 2. Alpha transparency
    if (cfg.taskbar_alpha < 255) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (!(ex & WS_EX_LAYERED)) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        }
        SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(cfg.taskbar_alpha), LWA_ALPHA);
    }

    // 3. Floating rounded taskbar
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (cfg.mod_floating_taskbar && w > 100 && h > 20) {
        int padX = 12;
        int padY = cfg.mod_compact_taskbar ? 6 : 3;
        int r = cfg.corner_radius > 0 ? cfg.corner_radius * 2 : 20;
        HRGN rgn = CreateRoundRectRgn(padX, padY, w - padX, h - padY, r, r);
        SetWindowRgn(hwnd, rgn, TRUE);
    } else {
        SetWindowRgn(hwnd, nullptr, TRUE);
    }

    // 4. Center taskbar task-list child (classic Win10/11 ReBar/MSTaskSwWClass)
    if (cfg.mod_center_taskbar) {
        HWND hRebar = FindWindowExW(hwnd, nullptr, L"ReBarWindow32", nullptr);
        if (hRebar) {
            HWND hTask = FindWindowExW(hRebar, nullptr, L"MSTaskSwWClass", nullptr);
            if (hTask) {
                RECT tr{};
                GetWindowRect(hTask, &tr);
                int tw = tr.right - tr.left;
                if (tw > 0 && tw < w - 120) {
                    int targetX = (w - tw) / 2;
                    SetWindowPos(hTask, nullptr, targetX, 0, tw, tr.bottom - tr.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
        }
    }
}

static BOOL CALLBACK EnumSecondaryTrays(HWND hwnd, LPARAM lParam) {
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 63);
    if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        bool restore = (lParam != 0);
        ApplyToTray(hwnd, g_cfg, restore);
    }
    return TRUE;
}

static void ApplyAllTrays(bool restore) {
    HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (primary) ApplyToTray(primary, g_cfg, restore);
    EnumWindows(EnumSecondaryTrays, restore ? 1 : 0);
}

static DWORD WINAPI TaskbarThread(LPVOID) {
    AwxLoadConfig(&g_cfg);
    ApplyAllTrays(false);
    while (g_running.load()) {
        // Re-apply periodically so Explorer theme/DPI/shell refreshes keep our style
        Sleep(1000);
        if (!g_running.load()) break;
        ApplyAllTrays(false);
    }
    ApplyAllTrays(true);
    return 0;
}

AWX_API int AWX_CALL AwxStartTaskbarMod(void) {
    if (g_running.exchange(true)) return 1;
    AwxLog(L"WIN", L"Starting Taskbar & Start customizer");
    g_hThread = CreateThread(nullptr, 0, TaskbarThread, nullptr, 0, nullptr);
    return g_hThread ? 1 : 0;
}

AWX_API void AWX_CALL AwxStopTaskbarMod(void) {
    if (!g_running.exchange(false)) return;
    if (g_hThread) {
        WaitForSingleObject(g_hThread, 3000);
        CloseHandle(g_hThread);
        g_hThread = nullptr;
    }
    ApplyAllTrays(true);
    AwxLog(L"WIN", L"Taskbar customizer stopped & restored");
}

AWX_API void AWX_CALL AwxRefreshTaskbar(void) {
    AwxLoadConfig(&g_cfg);
    ApplyAllTrays(false);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    return TRUE;
}
