# Awx — Windows UI Customization & Injection Suite Design

**Date:** 2026-12-22
**Target:** Windows 10 / Windows 11 (x64), cross-compiled from Linux with `x86_64-w64-mingw32-g++`

## Intent
Provide a Windhawk-style modular Windows UI customization suite with liquid/frosted glass window effects, taskbar & Start menu customization, and a live Dynamic Island overlay, installed and managed via `setupAwx.exe`.

## Goals
- Clean, modular C++20 architecture compiled into `setupAwx.exe` and 5 DLLs (`hook.dll`, `win.dll`, `winva.dll`, `kks.dll`, `mks.dll`).
- Injection-based runtime (no overwriting protected Windows system files).
- `setupAwx.exe` handles UAC-elevated installation to `C:\Program Files\Awx` (with optional `System32` copy), Windows Defender exclusion helper (via PowerShell `Add-MpPreference` option), Scheduled Task registration (auto-start at logon with highest privileges), and uninstallation.
- Self-contained MinHook-compatible or clean x64 inline-hooking / Win32 subclassing + DWM/DirectComposition rendering so everything builds cleanly with `mingw-w64` without external proprietary SDKs.

## Non-Goals
- Modifying signed Windows system binaries on disk or bypassing Windows Defender stealthily (user explicitly manages Defender exclusions on their own machine).
- Kernel-mode drivers (user-mode DLL injection & Win32/DWM/UI Automation APIs only).

## Approaches Considered
1. **System32 DLL Replacement / Proxy DLLs:** Fragile, blocked by Windows Resource Protection, breaks on Windows Update. Rejected.
2. **User-mode Injection + Modular DLLs (Chosen):** `setupAwx.exe` installs binaries, registers a UAC-elevated Scheduled Task (`AwxDaemon`), and launches the injector/host. `hook.dll` injects into `explorer.exe` (and target windows) and loads the specialized modules. Cleanly reversible via uninstall.

## Architecture & Module Responsibilities
- **`setupAwx.exe`** (Installer, Manager & Tray/UI Launcher):
  - Requests UAC elevation (`requireAdministrator` manifest).
  - Extracts/copies `hook.dll`, `win.dll`, `winva.dll`, `kks.dll`, `mks.dll` to `C:\Program Files\Awx` (and optionally copies `mks.dll`/`hook.dll` to `System32` if `--system32` or checkbox is selected).
  - Registers Scheduled Task `AwxAutoStart` (`ONLOGON`, `RL HIGHEST`) via `schtasks`.
  - Optionally adds `C:\Program Files\Awx` to Windows Defender exclusions.
  - Provides CLI flags (`/install`, `/uninstall`, `/inject`, `/status`) and a Win32 GUI/configurator window.
- **`mks.dll`** (Module, Config & IPC Core):
  - Shared configuration (`%ProgramData%\Awx\config.ini` / JSON-lite), logging (`%ProgramData%\Awx\awx.log`), named-pipe/shared-memory IPC, and module lifecycle manager.
- **`hook.dll`** (Core Injection & Hooking Engine):
  - Remote thread / `LoadLibraryW` x64 injector targeting `explorer.exe` and active app windows.
  - In-process hook dispatcher (IAT/inline x64 trampoline + Win32 window subclassing) that loads `win.dll`, `winva.dll`, and `kks.dll` inside the target host or overlay process.
- **`win.dll`** (Taskbar & Start Menu Customizer):
  - Subclasses `Shell_TrayWnd` / `Shell_SecondaryTrayWnd`, controls taskbar transparency, centered/floating/auto-hide/compact styling, corner radius, and Start button/menu visual tweaks.
- **`winva.dll`** (Liquid Glass & Frosted Glass DWM Engine):
  - Applies `DwmSetWindowAttribute` (Mica / Acrylic / Tabbed, dark mode, rounded corners, border color) and `SetWindowCompositionAttribute` (AccentPolicy: `ACCENT_ENABLE_ACRYLICBLURBEHIND` / `ACCENT_ENABLE_BLURBEHIND` with configurable tint & alpha) across Explorer and top-level windows via `SetWinEventHook` + `hook.dll`.
- **`kks.dll`** (Dynamic Island Overlay):
  - Creates a borderless, layered, top-most, rounded pill overlay (`WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW`) rendered with GDI+ / Direct2D frosted glass, smoothly animated expand/collapse on hover/click, displaying active window title, clock, CPU/RAM stats, and Windows media/audio state.

## Build & Verification
- CMake / Makefile using `x86_64-w64-mingw32-g++` (`-std=c++20 -O2`) producing all 6 binaries in `build/bin/`.
- Cross-compilation verification of all `.dll` exports, `.exe` manifest/resources, and PE headers (`x86_64-w64-mingw32-objdump` / `file`).
