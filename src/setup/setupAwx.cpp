#include "awx_common.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <cstdio>
#include <cwchar>
#include <string>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

// Resource IDs matching awx.rc
struct EmbeddedDll {
    int id;
    const wchar_t* name;
};

static const EmbeddedDll kDlls[] = {
    { 101, L"mks.dll" },
    { 102, L"winva.dll" },
    { 103, L"win.dll" },
    { 104, L"kks.dll" },
    { 105, L"hook.dll" },
};

// Dynamic function pointers for mks.dll & hook.dll
typedef int  (AWX_CALL* FnLoadConfig)(AwxConfig*);
typedef int  (AWX_CALL* FnSaveConfig)(const AwxConfig*);
typedef void (AWX_CALL* FnLog)(const wchar_t*, const wchar_t*);
typedef void (AWX_CALL* FnSignalRefresh)(void);
typedef int  (AWX_CALL* FnInjectExplorer)(const wchar_t*);
typedef int  (AWX_CALL* FnIsInjected)(void);
typedef void (AWX_CALL* FnEjectAll)(void);

static HMODULE g_hMks = nullptr;
static HMODULE g_hHook = nullptr;
static FnLoadConfig    pLoadConfig = nullptr;
static FnSaveConfig    pSaveConfig = nullptr;
static FnLog           pLog = nullptr;
static FnSignalRefresh pSignalRefresh = nullptr;
static FnInjectExplorer pInjectExplorer = nullptr;
static FnIsInjected    pIsInjected = nullptr;
static FnEjectAll      pEjectAll = nullptr;

static AwxConfig g_cfg{};

static std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    wchar_t* slash = wcsrchr(buf, L'\\');
    if (slash) *slash = L'\0';
    return buf;
}

static bool ExtractResourceToFile(int resId, const wchar_t* outPath) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hMem = LoadResource(nullptr, hRes);
    if (!hMem) return false;
    DWORD sz = SizeofResource(nullptr, hRes);
    const void* data = LockResource(hMem);
    if (!data || sz == 0) return false;

    HANDLE hFile = CreateFileW(outPath, GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        // File might be loaded in explorer.exe; if it already exists, keep it
        return GetFileAttributesW(outPath) != INVALID_FILE_ATTRIBUTES;
    }
    DWORD written = 0;
    WriteFile(hFile, data, sz, &written, nullptr);
    CloseHandle(hFile);
    return written == sz;
}

static bool ExtractAllDlls(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    bool ok = true;
    for (const auto& d : kDlls) {
        std::wstring dst = dir + L"\\" + d.name;
        if (!ExtractResourceToFile(d.id, dst.c_str())) ok = false;
    }
    return ok;
}

static bool LoadCoreDlls(const std::wstring& dir) {
    if (!g_hMks) {
        std::wstring mksPath = dir + L"\\mks.dll";
        g_hMks = LoadLibraryW(mksPath.c_str());
    }
    if (!g_hHook) {
        std::wstring hookPath = dir + L"\\hook.dll";
        g_hHook = LoadLibraryW(hookPath.c_str());
    }
    if (!g_hMks || !g_hHook) return false;

    pLoadConfig     = reinterpret_cast<FnLoadConfig>(reinterpret_cast<void*>(GetProcAddress(g_hMks, "AwxLoadConfig")));
    pSaveConfig     = reinterpret_cast<FnSaveConfig>(reinterpret_cast<void*>(GetProcAddress(g_hMks, "AwxSaveConfig")));
    pLog            = reinterpret_cast<FnLog>(reinterpret_cast<void*>(GetProcAddress(g_hMks, "AwxLog")));
    pSignalRefresh  = reinterpret_cast<FnSignalRefresh>(reinterpret_cast<void*>(GetProcAddress(g_hMks, "AwxSignalRefresh")));
    pInjectExplorer = reinterpret_cast<FnInjectExplorer>(reinterpret_cast<void*>(GetProcAddress(g_hHook, "AwxInjectExplorer")));
    pIsInjected     = reinterpret_cast<FnIsInjected>(reinterpret_cast<void*>(GetProcAddress(g_hHook, "AwxIsExplorerInjected")));
    pEjectAll       = reinterpret_cast<FnEjectAll>(reinterpret_cast<void*>(GetProcAddress(g_hHook, "AwxEjectAll")));

    return pLoadConfig && pSaveConfig && pInjectExplorer && pIsInjected && pEjectAll;
}

static void RunHiddenCmd(const std::wstring& exe, const std::wstring& args) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"open";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei) && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 15000);
        CloseHandle(sei.hProcess);
    }
}

static void RegisterScheduledTask(const std::wstring& exePath) {
    std::wstring args = L"/Create /F /TN \"" AWX_TASK_NAME L"\" /SC ONLOGON /RL HIGHEST /TR \"\\\"" + exePath + L"\\\" /daemon\"";
    RunHiddenCmd(L"schtasks.exe", args);
}

static void UnregisterScheduledTask() {
    RunHiddenCmd(L"schtasks.exe", L"/Delete /F /TN \"" AWX_TASK_NAME L"\"");
}

static void AddDefenderExclusion(const std::wstring& dir) {
    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -Command \"Add-MpPreference -ExclusionPath '" + dir + L"'\"";
    RunHiddenCmd(L"powershell.exe", args);
}

static void CopyDllsToSystem32(const std::wstring& srcDir) {
    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    for (const auto& d : kDlls) {
        std::wstring s = srcDir + L"\\" + d.name;
        std::wstring dst = std::wstring(sysDir) + L"\\" + d.name;
        CopyFileW(s.c_str(), dst.c_str(), FALSE);
    }
}

static void RemoveDllsFromSystem32() {
    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    for (const auto& d : kDlls) {
        std::wstring dst = std::wstring(sysDir) + L"\\" + d.name;
        DeleteFileW(dst.c_str());
    }
}

// GUI Control IDs
enum {
    IDC_GLASS_COMBO = 2001,
    IDC_MOD_LIQUID = 2010,
    IDC_MOD_FROSTED_TB,
    IDC_MOD_FLOATING_TB,
    IDC_MOD_CENTER_TB,
    IDC_MOD_START_GLASS,
    IDC_MOD_ISLAND,
    IDC_MOD_DARK_TITLE,
    IDC_MOD_ROUNDED,
    IDC_MOD_CONTEXT_BLUR,
    IDC_MOD_COMPACT_TB,
    IDC_OPT_PORTABLE = 2030,
    IDC_OPT_SYS32,
    IDC_OPT_SCHTASK,
    IDC_OPT_DEFENDER,
    IDC_BTN_APPLY = 2040,
    IDC_BTN_INSTALL,
    IDC_BTN_UNINSTALL,
    IDC_STATUS_LABEL = 2050
};

static HWND g_hWnd = nullptr;
static HFONT g_hFont = nullptr;
static HFONT g_hFontBold = nullptr;

static void SetStatus(const wchar_t* text) {
    if (g_hWnd) SetDlgItemTextW(g_hWnd, IDC_STATUS_LABEL, text);
}

static void SyncConfigFromUI() {
    LRESULT sel = SendDlgItemMessageW(g_hWnd, IDC_GLASS_COMBO, CB_GETCURSEL, 0, 0);
    g_cfg.glass_mode = (sel >= 0 && sel <= 3) ? static_cast<int32_t>(sel) : AWX_GLASS_LIQUID;

    auto chk = [&](int id) -> int32_t {
        return IsDlgButtonChecked(g_hWnd, id) == BST_CHECKED ? 1 : 0;
    };
    g_cfg.mod_liquid_glass     = chk(IDC_MOD_LIQUID);
    g_cfg.mod_frosted_taskbar  = chk(IDC_MOD_FROSTED_TB);
    g_cfg.mod_floating_taskbar = chk(IDC_MOD_FLOATING_TB);
    g_cfg.mod_center_taskbar   = chk(IDC_MOD_CENTER_TB);
    g_cfg.mod_start_glass      = chk(IDC_MOD_START_GLASS);
    g_cfg.mod_dynamic_island   = chk(IDC_MOD_ISLAND);
    g_cfg.mod_dark_titlebar    = chk(IDC_MOD_DARK_TITLE);
    g_cfg.mod_rounded_windows  = chk(IDC_MOD_ROUNDED);
    g_cfg.mod_context_blur     = chk(IDC_MOD_CONTEXT_BLUR);
    g_cfg.mod_compact_taskbar  = chk(IDC_MOD_COMPACT_TB);

    g_cfg.portable_mode        = chk(IDC_OPT_PORTABLE);
    g_cfg.copy_to_system32     = chk(IDC_OPT_SYS32);
}

static void SyncUIFromConfig() {
    SendDlgItemMessageW(g_hWnd, IDC_GLASS_COMBO, CB_SETCURSEL, g_cfg.glass_mode, 0);
    auto setChk = [&](int id, int32_t val) {
        CheckDlgButton(g_hWnd, id, val ? BST_CHECKED : BST_UNCHECKED);
    };
    setChk(IDC_MOD_LIQUID,       g_cfg.mod_liquid_glass);
    setChk(IDC_MOD_FROSTED_TB,   g_cfg.mod_frosted_taskbar);
    setChk(IDC_MOD_FLOATING_TB,  g_cfg.mod_floating_taskbar);
    setChk(IDC_MOD_CENTER_TB,    g_cfg.mod_center_taskbar);
    setChk(IDC_MOD_START_GLASS,  g_cfg.mod_start_glass);
    setChk(IDC_MOD_ISLAND,       g_cfg.mod_dynamic_island);
    setChk(IDC_MOD_DARK_TITLE,   g_cfg.mod_dark_titlebar);
    setChk(IDC_MOD_ROUNDED,      g_cfg.mod_rounded_windows);
    setChk(IDC_MOD_CONTEXT_BLUR, g_cfg.mod_context_blur);
    setChk(IDC_MOD_COMPACT_TB,   g_cfg.mod_compact_taskbar);

    setChk(IDC_OPT_PORTABLE,     g_cfg.portable_mode);
    setChk(IDC_OPT_SYS32,        g_cfg.copy_to_system32);
    CheckDlgButton(g_hWnd, IDC_OPT_SCHTASK, BST_CHECKED);
    CheckDlgButton(g_hWnd, IDC_OPT_DEFENDER, BST_CHECKED);
}

static HWND AddControl(const wchar_t* cls, const wchar_t* text, DWORD style,
                       int x, int y, int w, int h, int id, HFONT font) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, h, g_hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return c;
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_hWnd = hwnd;
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            int backdrop = 4; // Tabbed/Liquid
            DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));

            g_hFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            g_hFontBold = CreateFontW(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            AddControl(L"STATIC", L"Awx — Windows Kişiselleştirme & Mod Motoru", 0, 20, 14, 480, 24, 0, g_hFontBold);

            AddControl(L"STATIC", L"Cam Efekti Modu:", 0, 20, 50, 130, 22, 0, g_hFont);
            HWND cb = AddControl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 155, 47, 220, 140, IDC_GLASS_COMBO, g_hFont);
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"0 - Kapalı"));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1 - Buzlu Cam (Acrylic)"));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2 - Sıvı Cam (Liquid Glass)"));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"3 - Windows 11 Mica"));

            // Modular Mods Grid (2 columns)
            AddControl(L"BUTTON", L"Modüller (Windhawk Tarzı Seçim)", BS_GROUPBOX, 18, 84, 520, 180, 0, g_hFont);
            AddControl(L"BUTTON", L"Sıvı Cam Pencereler",         BS_AUTOCHECKBOX, 32, 110, 230, 22, IDC_MOD_LIQUID, g_hFont);
            AddControl(L"BUTTON", L"Buzlu Cam Görev Çubuğu",     BS_AUTOCHECKBOX, 32, 136, 230, 22, IDC_MOD_FROSTED_TB, g_hFont);
            AddControl(L"BUTTON", L"Yüzen Yuvarlak Görev Çubuğu",BS_AUTOCHECKBOX, 32, 162, 230, 22, IDC_MOD_FLOATING_TB, g_hFont);
            AddControl(L"BUTTON", L"Ortalanmış Görev Çubuğu",    BS_AUTOCHECKBOX, 32, 188, 230, 22, IDC_MOD_CENTER_TB, g_hFont);
            AddControl(L"BUTTON", L"Başlat Menüsü Cam Efekti",   BS_AUTOCHECKBOX, 32, 214, 230, 22, IDC_MOD_START_GLASS, g_hFont);

            AddControl(L"BUTTON", L"Dinamik Ada (Dynamic Island)", BS_AUTOCHECKBOX, 285, 110, 240, 22, IDC_MOD_ISLAND, g_hFont);
            AddControl(L"BUTTON", L"Koyu Başlık Çubuğu",           BS_AUTOCHECKBOX, 285, 136, 240, 22, IDC_MOD_DARK_TITLE, g_hFont);
            AddControl(L"BUTTON", L"Yuvarlatılmış Köşeler",        BS_AUTOCHECKBOX, 285, 162, 240, 22, IDC_MOD_ROUNDED, g_hFont);
            AddControl(L"BUTTON", L"Sağ Tık & Popup Camı",         BS_AUTOCHECKBOX, 285, 188, 240, 22, IDC_MOD_CONTEXT_BLUR, g_hFont);
            AddControl(L"BUTTON", L"Kompakt Görev Çubuğu",         BS_AUTOCHECKBOX, 285, 214, 240, 22, IDC_MOD_COMPACT_TB, g_hFont);

            // Deployment & System Options
            AddControl(L"BUTTON", L"Kurulum & Taşınabilirlik Seçenekleri", BS_GROUPBOX, 18, 274, 520, 92, 0, g_hFont);
            AddControl(L"BUTTON", L"Taşınabilir Mod (Gömülü DLL)",          BS_AUTOCHECKBOX, 32, 300, 230, 22, IDC_OPT_PORTABLE, g_hFont);
            AddControl(L"BUTTON", L"DLL'leri System32'ye Kopyala",          BS_AUTOCHECKBOX, 32, 326, 230, 22, IDC_OPT_SYS32, g_hFont);
            AddControl(L"BUTTON", L"Zamanlanmış Görev (Otomatik Başlat)",   BS_AUTOCHECKBOX, 285, 300, 245, 22, IDC_OPT_SCHTASK, g_hFont);
            AddControl(L"BUTTON", L"Windows Defender İstisnası Ekle",       BS_AUTOCHECKBOX, 285, 326, 245, 22, IDC_OPT_DEFENDER, g_hFont);

            // Action Buttons
            AddControl(L"BUTTON", L"Uygula ve Enjekte Et", BS_DEFPUSHBUTTON, 18, 380, 175, 36, IDC_BTN_APPLY, g_hFont);
            AddControl(L"BUTTON", L"Sisteme Kur (Program Files)", 0, 203, 380, 185, 36, IDC_BTN_INSTALL, g_hFont);
            AddControl(L"BUTTON", L"Durdur / Kaldır", 0, 398, 380, 140, 36, IDC_BTN_UNINSTALL, g_hFont);

            AddControl(L"STATIC", L"Durum: Hazır (Tüm DLL'ler gömülü)", 0, 20, 428, 518, 22, IDC_STATUS_LABEL, g_hFont);

            SyncUIFromConfig();
            if (pIsInjected && pIsInjected()) {
                SetStatus(L"Durum: Aktif (hook.dll explorer.exe içine enjekte edilmiş)");
            }
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == IDC_BTN_APPLY) {
                SyncConfigFromUI();
                std::wstring dir = g_cfg.portable_mode ? GetExeDir() : std::wstring(AWX_INSTALL_DIR);
                ExtractAllDlls(dir);
                if (g_cfg.copy_to_system32) CopyDllsToSystem32(dir);
                if (pSaveConfig) pSaveConfig(&g_cfg);
                int rc = pInjectExplorer ? pInjectExplorer(dir.c_str()) : -1;
                if (rc == 0) SetStatus(L"Durum: Modlar uygulandı ve explorer.exe içine enjekte edildi!");
                else {
                    wchar_t msg[128] = {};
                    _snwprintf(msg, 127, L"Durum: Enjeksiyon kodu: %d (Yönetici izni / Defender kontrol edin)", rc);
                    SetStatus(msg);
                }
            } else if (id == IDC_BTN_INSTALL) {
                SyncConfigFromUI();
                g_cfg.portable_mode = 0;
                std::wstring installDir = AWX_INSTALL_DIR;
                ExtractAllDlls(installDir);
                std::wstring dstExe = installDir + L"\\setupAwx.exe";
                wchar_t curExe[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                CopyFileW(curExe, dstExe.c_str(), FALSE);
                if (g_cfg.copy_to_system32) CopyDllsToSystem32(installDir);
                if (IsDlgButtonChecked(hwnd, IDC_OPT_DEFENDER) == BST_CHECKED) AddDefenderExclusion(installDir);
                if (IsDlgButtonChecked(hwnd, IDC_OPT_SCHTASK) == BST_CHECKED) RegisterScheduledTask(dstExe);
                if (pSaveConfig) pSaveConfig(&g_cfg);
                int rc = pInjectExplorer ? pInjectExplorer(installDir.c_str()) : -1;
                SetStatus(rc == 0
                    ? L"Durum: Program Files\\Awx kuruldu, görev eklendi ve enjekte edildi!"
                    : L"Durum: Kurulum tamamlandı (Enjeksiyon kodu hata verdi).");
            } else if (id == IDC_BTN_UNINSTALL) {
                if (pEjectAll) pEjectAll();
                Sleep(600);
                UnregisterScheduledTask();
                RemoveDllsFromSystem32();
                SetStatus(L"Durum: Modüller durduruldu, zamanlanmış görev ve System32 kopyaları temizlendi.");
            }
            return 0;
        }
        case WM_DESTROY:
            if (g_hFont) DeleteObject(g_hFont);
            if (g_hFontBold) DeleteObject(g_hFontBold);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int nCmdShow) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    std::wstring exeDir = GetExeDir();
    ExtractAllDlls(exeDir);
    LoadCoreDlls(exeDir);

    awx_config_set_defaults(&g_cfg);
    if (pLoadConfig) pLoadConfig(&g_cfg);

    // Handle CLI modes
    if (cmdLine && cmdLine[0]) {
        if (wcsstr(cmdLine, L"/daemon") || wcsstr(cmdLine, L"/inject")) {
            std::wstring targetDir = g_cfg.portable_mode ? exeDir : std::wstring(AWX_INSTALL_DIR);
            ExtractAllDlls(targetDir);
            if (pInjectExplorer) pInjectExplorer(targetDir.c_str());
            return 0;
        }
        if (wcsstr(cmdLine, L"/uninstall")) {
            if (pEjectAll) pEjectAll();
            Sleep(600);
            UnregisterScheduledTask();
            RemoveDllsFromSystem32();
            return 0;
        }
        if (wcsstr(cmdLine, L"/install")) {
            std::wstring installDir = AWX_INSTALL_DIR;
            ExtractAllDlls(installDir);
            std::wstring dstExe = installDir + L"\\setupAwx.exe";
            wchar_t curExe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, curExe, MAX_PATH);
            CopyFileW(curExe, dstExe.c_str(), FALSE);
            AddDefenderExclusion(installDir);
            RegisterScheduledTask(dstExe);
            if (pInjectExplorer) pInjectExplorer(installDir.c_str());
            return 0;
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(22, 26, 36));
    wc.lpszClassName = L"AwxSetupWindowClass";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Awx — Windows Kişiselleştirme Merkezi",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 572, 495,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
