# Awx — Windows UI Customization & Mod Suite

Windhawk-style modular Windows 10/11 (x64) UI customization suite with **Liquid Glass / Frosted Glass (Acrylic/Mica)**, **Taskbar & Start Menu mods**, and a **Dynamic Island** live overlay — packaged into a single portable `setupAwx.exe` with all DLLs embedded.

## Modules
- **`setupAwx.exe`** — Portable UAC-elevated installer, mod configurator GUI, Scheduled Task (`AwxAutoStart`) & Defender exclusion helper. Embeds all 5 DLLs (`RCDATA`).
- **`mks.dll`** — Shared configuration (`config.ini`), logging (`awx.log`), and IPC core.
- **`hook.dll`** — x64 `explorer.exe` injector and live module host.
- **`winva.dll`** — DWM Liquid Glass, Frosted Acrylic, Mica, Dark Titlebar, Rounded Corners & Context Menu Blur engine.
- **`win.dll`** — Taskbar glass, alpha transparency, floating rounded taskbar, compact & centered taskbar mods.
- **`kks.dll`** — GDI+ layered Dynamic Island pill overlay with smooth hover expansion, active window title, clock, and live CPU/RAM stats.

## Build (Linux → Windows x64 via MinGW-w64)
```bash
sudo apt-get install -y mingw-w64
make all
make test
```
Output binaries are generated in `build/bin/`.
