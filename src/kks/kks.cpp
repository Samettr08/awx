#define AWX_BUILD_DLL
#include "kks_api.h"
#include "mks_api.h"
#include "winva_api.h"

#include <objidl.h>
#include <gdiplus.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwchar>

static std::atomic<bool> g_running{false};
static HANDLE g_hThread = nullptr;
static DWORD  g_threadId = 0;
static HWND   g_hwnd = nullptr;
static AwxConfig g_cfg{};

static wchar_t g_customTitle[128] = {};
static wchar_t g_customSub[128]   = {};
static bool    g_hovered = false;
static float   g_animT = 0.0f; // 0.0 = compact, 1.0 = expanded

static ULARGE_INTEGER g_prevIdle{}, g_prevKernel{}, g_prevUser{};
static int g_cpuPct = 0;

static void UpdateCpuUsage() {
    FILETIME idleFt{}, kernelFt{}, userFt{};
    if (!GetSystemTimes(&idleFt, &kernelFt, &userFt)) return;
    ULARGE_INTEGER idle, kernel, user;
    idle.LowPart = idleFt.dwLowDateTime;     idle.HighPart = idleFt.dwHighDateTime;
    kernel.LowPart = kernelFt.dwLowDateTime; kernel.HighPart = kernelFt.dwHighDateTime;
    user.LowPart = userFt.dwLowDateTime;     user.HighPart = userFt.dwHighDateTime;

    if (g_prevKernel.QuadPart != 0) {
        ULONGLONG dIdle = idle.QuadPart - g_prevIdle.QuadPart;
        ULONGLONG dTotal = (kernel.QuadPart - g_prevKernel.QuadPart) + (user.QuadPart - g_prevUser.QuadPart);
        if (dTotal > 0) {
            int pct = static_cast<int>(100.0 * (1.0 - static_cast<double>(dIdle) / static_cast<double>(dTotal)));
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            g_cpuPct = pct;
        }
    }
    g_prevIdle = idle; g_prevKernel = kernel; g_prevUser = user;
}

static void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void RenderIsland(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;

    int baseW = g_cfg.island_width > 0 ? g_cfg.island_width : 300;
    int baseH = g_cfg.island_height > 0 ? g_cfg.island_height : 38;
    int expW  = baseW + 140;
    int expH  = baseH + 54;

    int curW = static_cast<int>(baseW + (expW - baseW) * g_animT);
    int curH = static_cast<int>(baseH + (expH - baseH) * g_animT);

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int posX = (screenW - curW) / 2;
    int posY = 10;

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = curW;
    bmi.bmiHeader.biHeight = -curH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pvBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &pvBits, nullptr, 0);
    HBITMAP hOld = static_cast<HBITMAP>(SelectObject(hdcMem, hBmp));

    {
        Gdiplus::Graphics g(hdcMem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        float r = (g_animT < 0.5f) ? (curH * 0.48f) : 22.0f;
        Gdiplus::GraphicsPath pill;
        AddRoundedRectPath(pill, 1.0f, 1.0f, static_cast<float>(curW - 2), static_cast<float>(curH - 2), r);

        // Liquid/Frosted dark glass fill
        BYTE bgAlpha = static_cast<BYTE>(210 + static_cast<int>(25 * g_animT));
        Gdiplus::LinearGradientBrush bgBrush(
            Gdiplus::PointF(0, 0),
            Gdiplus::PointF(0, static_cast<float>(curH)),
            Gdiplus::Color(bgAlpha, 18, 24, 38),
            Gdiplus::Color(bgAlpha, 10, 14, 24));
        g.FillPath(&bgBrush, &pill);

        // Specular rim border
        Gdiplus::Pen rimPen(Gdiplus::Color(110, 140, 200, 255), 1.2f);
        g.DrawPath(&rimPen, &pill);

        // Status dot
        Gdiplus::SolidBrush dotBrush(Gdiplus::Color(255, 56, 189, 248));
        g.FillEllipse(&dotBrush, 14.0f, (baseH - 8.0f) * 0.5f, 8.0f, 8.0f);

        // Foreground app title or custom text
        wchar_t titleBuf[128] = {};
        if (g_customTitle[0]) {
            wcsncpy(titleBuf, g_customTitle, 127);
        } else {
            HWND fg = GetForegroundWindow();
            if (fg && fg != hwnd) {
                GetWindowTextW(fg, titleBuf, 64);
            }
            if (!titleBuf[0]) wcscpy(titleBuf, L"Awx Dynamic Island");
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeBuf[16] = {};
        _snwprintf(timeBuf, 15, L"%02d:%02d", st.wHour, st.wMinute);

        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font titleFont(&ff, 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
        Gdiplus::Font subFont(&ff, 9.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
        Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(245, 248, 250, 252));
        Gdiplus::SolidBrush mutedBrush(Gdiplus::Color(200, 148, 163, 184));

        Gdiplus::StringFormat sf;
        sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::RectF titleRc(28.0f, 8.0f, static_cast<float>(curW - 90), 22.0f);
        g.DrawString(titleBuf, -1, &titleFont, titleRc, &sf, &whiteBrush);

        Gdiplus::RectF timeRc(static_cast<float>(curW - 56), 8.0f, 46.0f, 22.0f);
        g.DrawString(timeBuf, -1, &titleFont, timeRc, &sf, &mutedBrush);

        if (g_animT > 0.35f) {
            MEMORYSTATUSEX ms{};
            ms.dwLength = sizeof(ms);
            GlobalMemoryStatusEx(&ms);

            wchar_t subBuf[128] = {};
            if (g_customSub[0]) {
                wcsncpy(subBuf, g_customSub, 127);
            } else {
                _snwprintf(subBuf, 127, L"CPU: %d%%   RAM: %lu%%   Liquid Glass Aktif",
                           g_cpuPct, static_cast<unsigned long>(ms.dwMemoryLoad));
            }
            Gdiplus::RectF subRc(28.0f, 44.0f, static_cast<float>(curW - 44), 28.0f);
            g.DrawString(subBuf, -1, &subFont, subRc, &sf, &mutedBrush);
        }
    }

    POINT ptDst{posX, posY};
    SIZE  szDst{curW, curH};
    POINT ptSrc{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, hdcScreen, &ptDst, &szDst, hdcMem, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(hdcMem, hOld);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
}

static LRESULT CALLBACK IslandWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEMOVE:
            if (!g_hovered) {
                g_hovered = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
            }
            return 0;
        case WM_MOUSELEAVE:
            g_hovered = false;
            return 0;
        case WM_TIMER:
            if (wp == 1) {
                float target = g_hovered ? 1.0f : 0.0f;
                g_animT += (target - g_animT) * 0.25f;
                if (std::fabs(target - g_animT) < 0.01f) g_animT = target;
                RenderIsland(hwnd);
            } else if (wp == 2) {
                UpdateCpuUsage();
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI IslandThread(LPVOID) {
    Gdiplus::GdiplusStartupInput gdipIn{};
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, nullptr);

    AwxLoadConfig(&g_cfg);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = IslandWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"AwxDynamicIslandClass";
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"AwxDynamicIsland",
        WS_POPUP,
        0, 0, g_cfg.island_width, g_cfg.island_height,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (g_hwnd) {
        if (g_cfg.mod_dynamic_island) {
            ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
            RenderIsland(g_hwnd);
        }
        SetTimer(g_hwnd, 1, 33, nullptr);   // ~30fps smooth animation
        SetTimer(g_hwnd, 2, 1000, nullptr); // 1s CPU stats
    }

    MSG msg{};
    while (g_running.load() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_hwnd) {
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
    }
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    Gdiplus::GdiplusShutdown(gdipToken);
    return 0;
}

AWX_API int AWX_CALL AwxStartIsland(void) {
    if (g_running.exchange(true)) return 1;
    AwxLog(L"KKS", L"Starting Dynamic Island overlay");
    g_hThread = CreateThread(nullptr, 0, IslandThread, nullptr, 0, &g_threadId);
    return g_hThread ? 1 : 0;
}

AWX_API void AWX_CALL AwxStopIsland(void) {
    if (!g_running.exchange(false)) return;
    if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    if (g_threadId) PostThreadMessageW(g_threadId, WM_QUIT, 0, 0);
    if (g_hThread) {
        WaitForSingleObject(g_hThread, 3000);
        CloseHandle(g_hThread);
        g_hThread = nullptr;
    }
    AwxLog(L"KKS", L"Dynamic Island stopped");
}

AWX_API void AWX_CALL AwxRefreshIsland(void) {
    AwxLoadConfig(&g_cfg);
    if (g_hwnd) {
        ShowWindow(g_hwnd, g_cfg.mod_dynamic_island ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (g_cfg.mod_dynamic_island) RenderIsland(g_hwnd);
    }
}

AWX_API void AWX_CALL AwxSetIslandText(const wchar_t* title, const wchar_t* subtitle) {
    if (title) wcsncpy(g_customTitle, title, 127);
    else g_customTitle[0] = L'\0';
    if (subtitle) wcsncpy(g_customSub, subtitle, 127);
    else g_customSub[0] = L'\0';
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hModule);
    return TRUE;
}
