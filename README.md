# QuickView

A fast, lightweight, offline native Windows 10/11 desktop app inspired by macOS **Preview** and **Quick Look**.

- **View:** PDFs, images, videos, Excel spreadsheets (`.xlsx`), and PowerPoint presentations (`.ppt`, `.pptx`).
- **Light editing:** PDFs (annotate, sign, rearrange pages) and images (crop, rotate, resize, convert) with undo/redo.
- **Explorer preview:** Global keyboard shortcut (`Ctrl+Shift+Space`) straight from File Explorer or the Desktop.
- **Priorities:** Never damage files, stay stable, be fast, look clean. Fully offline with zero telemetry.

---

## Current Status

**Stage 8 — Explorer Preview & System Tray Integration**
- **Single instance** via `QLocalServer` / `QLocalSocket` (`SingleInstanceGuard`) — launching a second instance forwards the file path (full Unicode) or activates the existing window.
- **System tray** (`TrayController`) with custom vector-drawn icon, **Start with Windows** toggle (`HKCU\...\Run\QuickView`, launches with `--tray`), **Preview Shortcut…** dialog, **Open QuickView**, and **Quit**.
- **Global shortcut** (`GlobalHotkey`, default **`Ctrl+Shift+Space`**, configurable via `HotkeyDialog` and persisted in `QSettings`) using Win32 `RegisterHotKey` with conflict detection and fallback.
- **Explorer & Desktop selection** (`ExplorerSelection`) via Win32/COM (`Microsoft::WRL::ComPtr` RAII):
  - Handles **multiple Explorer windows and Windows 11 tabs** (`ShellTabWindowClass` active-tab HWND matching) plus the **Desktop** (`SWC_DESKTOP`).
  - Reads full Unicode paths with `SIGDN_FILESYSPATH` (no `MAX_PATH` truncation).
  - **Ignores** the shortcut outside Explorer/Desktop, or while renaming/typing in a text control (`GetGUIThreadInfo` class check + `IUIAutomation` focused control-type check).
- Pressing the same shortcut or **`Esc`** closes the preview cleanly (closing unmodified/read-only previews immediately stops video audio and removes temp PowerPoint PDFs).
- All viewers from Stages 2–7 active.

---

## Architecture

```text
src/
  app/       App metadata, entry point, MainWindow
  viewers/   IViewer interface, ViewerRegistry, StatusViewer
             (pdf/, image/, video/, sheet/, office/ added in Stages 2–7)
  shell/     Tray icon, global hotkey, Explorer COM integration (Stage 8)
tests/       Automated Qt Test checks and sample file fixtures
scripts/     Build helper script
```

---

## Prerequisites

- Windows 10/11 (x64)
- Visual Studio 2022 Build Tools (MSVC 14.4x, CMake, Ninja, Windows 10/11 SDK)
- Qt 6.8 MSVC 2022 64-bit (`qtbase`, `qtimageformats`, `qtmultimedia`) installed at `C:\Qt\<version>\msvc2022_64`
- `vcpkg` dependencies (`libmupdf` static x64-windows) built via [vcpkg.json](vcpkg.json) into `C:\vcpkg_qv\installed\x64-windows`
- Optional / later stages:
  - QXlsx (Stage 6)
  - LibreOffice (Stage 7, `.ppt`/`.pptx` only)
  - Inno Setup 6 (Stage 9, installer packaging)

---

## Build & Test

Using the included PowerShell script (automatically loads VS 2022 `vcvars64.bat`, bundled CMake/Ninja, and auto-detects Qt under `C:\Qt`):

```powershell
# Release build + run tests
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Release -RunTests

# Debug build
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Debug -RunTests
```

Executable output:
- `build\Release\bin\QuickView.exe` (or `build\Debug\bin\QuickView.exe`)

---

## Running & Opening Files (Stage 1)

From PowerShell (with Qt's `bin` folder on `PATH` until Stage 9 packages DLLs with `windeployqt`):

```powershell
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
.\build\Release\bin\QuickView.exe
```

Ways to open a file:
1. **Open button / `Ctrl+O` / `File → Open…`**
2. **Drag and drop** a file onto the window
3. **Command line:** `.\build\Release\bin\QuickView.exe "C:\path\to\file.pdf"`
4. **File → Open Recent** for recently opened files
5. **"Open with" / Double-click:** Explorer passes the selected file path as the first CLI argument, which `QuickView.exe` opens automatically. Full packaging (so Qt DLLs are co-located) happens in Stage 9.

---

## Roadmap

1. [x] Project setup and main window with file opening
2. [x] PDF viewing (MuPDF)
3. [x] Images (view, rotate, crop, resize, convert)
4. [x] PDF editing and undo/redo
5. [x] Video playback (Qt Multimedia)
6. [x] Excel `.xlsx` read-only viewer (QXlsx)
7. [x] PowerPoint read-only preview (headless LibreOffice)
8. [x] Explorer preview (tray, global hotkey, COM selection)
9. [ ] Packaging with `windeployqt` and installer
