#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  define AWX_CALL __stdcall
#  ifdef AWX_BUILD_DLL
#    define AWX_API extern "C" __declspec(dllexport)
#  else
#    define AWX_API extern "C" __declspec(dllimport)
#  endif
#else
#  define AWX_CALL
#  define AWX_API extern "C"
#endif

// Glass rendering modes
enum AwxGlassMode : int {
    AWX_GLASS_OFF     = 0,
    AWX_GLASS_FROSTED = 1, // Acrylic / Frosted Blur
    AWX_GLASS_LIQUID  = 2, // Liquid Glass (Mica Alt / Tabbed + Acrylic + Specular border)
    AWX_GLASS_MICA    = 3  // Windows 11 Mica
};

// Shared IPC & Event names
#define AWX_SHUTDOWN_EVENT_NAME L"Global\\AwxSuiteShutdownEvent"
#define AWX_REFRESH_EVENT_NAME  L"Global\\AwxSuiteRefreshEvent"
#define AWX_PIPE_NAME           L"\\\\.\\pipe\\AwxSuiteIPC"
#define AWX_TASK_NAME           L"AwxAutoStart"
#define AWX_INSTALL_DIR         L"C:\\Program Files\\Awx"
#define AWX_DATA_DIR            L"C:\\ProgramData\\Awx"
#define AWX_CONFIG_FILE         L"C:\\ProgramData\\Awx\\config.ini"
#define AWX_LOG_FILE            L"C:\\ProgramData\\Awx\\awx.log"

struct AwxConfig {
    int32_t  glass_mode;          // AwxGlassMode
    uint32_t glass_tint_rgba;     // ABGR/RGBA tint for acrylic/liquid glass
    int32_t  taskbar_alpha;       // 0..255
    int32_t  corner_radius;       // px (default 12)
    int32_t  island_width;        // px (default 300)
    int32_t  island_height;       // px (default 38)

    // Windhawk-style modular feature toggles (0 or 1)
    int32_t  mod_liquid_glass;    // Liquid / Frosted glass on top-level windows
    int32_t  mod_frosted_taskbar; // Frosted / Acrylic taskbar background
    int32_t  mod_floating_taskbar;// Floating rounded taskbar
    int32_t  mod_center_taskbar;  // Center taskbar icons / layout nudge
    int32_t  mod_start_glass;     // Start menu & search glass
    int32_t  mod_dynamic_island;  // Dynamic Island top-center overlay
    int32_t  mod_dark_titlebar;   // Immersive dark titlebars
    int32_t  mod_rounded_windows; // Force rounded corners on Windows 11
    int32_t  mod_context_blur;    // Context menus & popups glass blur
    int32_t  mod_compact_taskbar; // Compact taskbar height

    // Deployment options
    int32_t  copy_to_system32;    // Also copy DLLs to C:\Windows\System32
    int32_t  portable_mode;       // Run from current directory without Program Files install
};

inline void awx_config_set_defaults(AwxConfig* cfg) {
    if (!cfg) return;
    cfg->glass_mode           = AWX_GLASS_LIQUID;
    cfg->glass_tint_rgba      = 0xAA141B29u;
    cfg->taskbar_alpha        = 215;
    cfg->corner_radius        = 12;
    cfg->island_width         = 300;
    cfg->island_height        = 38;

    cfg->mod_liquid_glass     = 1;
    cfg->mod_frosted_taskbar  = 1;
    cfg->mod_floating_taskbar = 1;
    cfg->mod_center_taskbar   = 0;
    cfg->mod_start_glass      = 1;
    cfg->mod_dynamic_island   = 1;
    cfg->mod_dark_titlebar    = 1;
    cfg->mod_rounded_windows  = 1;
    cfg->mod_context_blur     = 1;
    cfg->mod_compact_taskbar  = 0;

    cfg->copy_to_system32     = 0;
    cfg->portable_mode        = 1;
}

inline std::string awx_config_serialize(const AwxConfig* cfg) {
    if (!cfg) return "";
    std::ostringstream os;
    os << "[Awx]\n"
       << "glass_mode=" << cfg->glass_mode << "\n"
       << "glass_tint_rgba=" << cfg->glass_tint_rgba << "\n"
       << "taskbar_alpha=" << cfg->taskbar_alpha << "\n"
       << "corner_radius=" << cfg->corner_radius << "\n"
       << "island_width=" << cfg->island_width << "\n"
       << "island_height=" << cfg->island_height << "\n"
       << "mod_liquid_glass=" << cfg->mod_liquid_glass << "\n"
       << "mod_frosted_taskbar=" << cfg->mod_frosted_taskbar << "\n"
       << "mod_floating_taskbar=" << cfg->mod_floating_taskbar << "\n"
       << "mod_center_taskbar=" << cfg->mod_center_taskbar << "\n"
       << "mod_start_glass=" << cfg->mod_start_glass << "\n"
       << "mod_dynamic_island=" << cfg->mod_dynamic_island << "\n"
       << "mod_dark_titlebar=" << cfg->mod_dark_titlebar << "\n"
       << "mod_rounded_windows=" << cfg->mod_rounded_windows << "\n"
       << "mod_context_blur=" << cfg->mod_context_blur << "\n"
       << "mod_compact_taskbar=" << cfg->mod_compact_taskbar << "\n"
       << "copy_to_system32=" << cfg->copy_to_system32 << "\n"
       << "portable_mode=" << cfg->portable_mode << "\n";
    return os.str();
}

inline int32_t awx_clamp_i32(long v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return static_cast<int32_t>(v);
}

inline void awx_config_parse_string(const char* text, AwxConfig* cfg) {
    if (!text || !cfg) return;
    std::istringstream is(text);
    std::string line;
    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '[' || line[0] == '#' || line[0] == ';') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        char* endp = nullptr;
        long num = std::strtol(val.c_str(), &endp, 10);
        if (endp == val.c_str()) continue;

        if (key == "glass_mode")           cfg->glass_mode = awx_clamp_i32(num, AWX_GLASS_OFF, AWX_GLASS_MICA);
        else if (key == "glass_tint_rgba") cfg->glass_tint_rgba = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (key == "taskbar_alpha")   cfg->taskbar_alpha = awx_clamp_i32(num, 30, 255);
        else if (key == "corner_radius")   cfg->corner_radius = awx_clamp_i32(num, 0, 32);
        else if (key == "island_width")    cfg->island_width = awx_clamp_i32(num, 180, 700);
        else if (key == "island_height")   cfg->island_height = awx_clamp_i32(num, 26, 80);
        else if (key == "mod_liquid_glass")     cfg->mod_liquid_glass = num ? 1 : 0;
        else if (key == "mod_frosted_taskbar")  cfg->mod_frosted_taskbar = num ? 1 : 0;
        else if (key == "mod_floating_taskbar") cfg->mod_floating_taskbar = num ? 1 : 0;
        else if (key == "mod_center_taskbar")   cfg->mod_center_taskbar = num ? 1 : 0;
        else if (key == "mod_start_glass")      cfg->mod_start_glass = num ? 1 : 0;
        else if (key == "mod_dynamic_island")   cfg->mod_dynamic_island = num ? 1 : 0;
        else if (key == "mod_dark_titlebar")    cfg->mod_dark_titlebar = num ? 1 : 0;
        else if (key == "mod_rounded_windows")  cfg->mod_rounded_windows = num ? 1 : 0;
        else if (key == "mod_context_blur")     cfg->mod_context_blur = num ? 1 : 0;
        else if (key == "mod_compact_taskbar")  cfg->mod_compact_taskbar = num ? 1 : 0;
        else if (key == "copy_to_system32")     cfg->copy_to_system32 = num ? 1 : 0;
        else if (key == "portable_mode")        cfg->portable_mode = num ? 1 : 0;
    }
}
