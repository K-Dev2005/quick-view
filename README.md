# QuickGlance

A fast, lightweight, offline native Windows 10/11 desktop app inspired by macOS **Preview** and **Quick Look**.

- **View:** PDFs, images (JPG, PNG, WEBP, BMP, TIFF), videos (MP4, MKV, AVI, MOV), Excel spreadsheets (`.xlsx`), CSV files (`.csv`), Word documents (`.doc`, `.docx`), and PowerPoint presentations (`.ppt`, `.pptx`).
- **Light editing with Undo/Redo:**
  - **PDF:** highlight, sticky text notes, image signature placement/move/resize, reorder pages (buttons or drag-and-drop thumbnails), delete pages, merge PDFs.
  - **Images:** zoom, rotate 90° left/right, interactive crop, resize with aspect lock, format conversion (PNG/JPEG/WebP/BMP/TIFF).
- **Explorer preview:** system tray icon, single instance, optional start with Windows, configurable global shortcut (**`Ctrl+Space`**) across multiple Explorer windows, Windows 11 tabs, and the Desktop — ignores renaming/typing in text boxes.
- **Safety & privacy:** never overwrites an original file without asking, atomic saves, off-thread rendering/loading/conversion, per-session temp cache deleted on exit (with Win32 Job Object cleanup), full Unicode filename support, zero telemetry, 100% offline.
- **Instant previews:** keeps a warm viewer pool alive across `Esc`/`Ctrl+Space` cycles, a bounded LRU cache for parsed `.xlsx`/`.csv` sheets (12 entries), and a warm headless LibreOffice UNO daemon + bounded session PDF cache (32 entries / 128 MB) with gentle Explorer selection pre-warming for `.doc`/`.docx`/`.ppt`/`.pptx`.

---

## Release Status (v1.0.0 — All 9 Stages Complete)

1. [x] Project setup and main window with file opening
2. [x] PDF viewing (MuPDF 1.28.7)
3. [x] Images (view, rotate, crop, resize, convert)
4. [x] PDF editing and undo/redo (highlight, notes, signature, reorder, delete, merge)
5. [x] Video playback (Qt Multimedia FFmpeg backend)
6. [x] Excel `.xlsx` read-only viewer (QXlsx `v1.5.1.1`)
7. [x] PowerPoint read-only preview (headless LibreOffice → temp PDF)
8. [x] Explorer preview (tray, single instance, configurable global hotkey, COM selection)
9. [x] Packaging with `windeployqt` and Inno Setup 6 installer

---

## Installing & Using (End Users)

Run **`dist\QuickGlance-Setup-1.0.0-x64.exe`**.

- No Qt, Visual Studio, vcpkg, or developer tools are needed on the target PC (MSVC CRT, Qt 6, FFmpeg, and MuPDF dependencies are all bundled).
- **Optional:** Install [LibreOffice](https://www.libreoffice.org) only if you want Word (`.doc`/`.docx`) or PowerPoint (`.ppt`/`.pptx`) previews. All other formats work without it.
- During setup you can optionally:
  - Add QuickGlance to File Explorer's **"Open with"** menu for all supported extensions (does not hijack your existing default apps).
  - Start QuickGlance quietly in the system tray when Windows starts (`--tray`).
  - Create a Desktop shortcut.

### Everyday Shortcuts

| Context | Shortcut | Action |
| :--- | :--- | :--- |
| Global (Explorer / Desktop) | `Ctrl+Space` *(configurable)* | Open/close instant preview for selected file |
| Preview window | `Esc` | Close inner mode (search/crop/fullscreen) or hide preview |
| General | `Ctrl+O` / `Ctrl+W` | Open file / Close file |
| Editing (PDF & Images) | `Ctrl+Z` / `Ctrl+Y` (`Ctrl+Shift+Z`) | Undo / Redo |
| Editing (PDF & Images) | `Ctrl+S` / `Ctrl+Shift+S` | Save (asks before overwriting) / Save As… |
| PDF | `Ctrl+F`, `F3` / `Shift+F3` | Find text, next / previous match |
| PDF | `Ctrl+B`, `Ctrl+1` / `Ctrl+0` | Toggle thumbnails, Fit Width / Fit Page |
| PDF & Images | `Ctrl++` / `Ctrl+-` / `Ctrl+Wheel` | Zoom in / out |
| Images | `Ctrl+L` / `Ctrl+R` | Rotate 90° left / right |
| Images | `Ctrl+0` / `Ctrl+1` | Fit to window / Actual size (100%) |
| Video | `Space`, `←`/`→`, `↑`/`↓`, `M`, `F`/`F11` | Play/pause, seek ±5 s, volume, mute, fullscreen |
| Excel & CSV (`.xlsx`, `.csv`) | `Ctrl+C` | Copy selected cells as TSV |

To change the global preview shortcut: right-click the **QuickGlance tray icon → Preview Shortcut…** (or **Help → Preview Shortcut…**).

---

## Architecture

```text
src/
  app/
    AppInfo.h, main.cpp, MainWindow.*   App shell, menus, undo/redo host, safe save
    quickview.ico, quickview.rc         Multi-res app icon & Windows version metadata
  viewers/
    IViewer.h, ViewerRegistry.*, StatusViewer.*
    pdf/                                MuPDF off-thread viewer, virtual edit model, atomic export
    image/                              Qt Image off-thread loader, crop/resize/convert, undo/redo
    video/                              Qt Multimedia FFmpeg player, fullscreen, seek, volume
    sheet/                              QXlsx off-thread sparse read-only table & sheet tabs
    office/                             Warm LibreOffice UNO daemon + session PDF cache -> read-only PDF preview
  shell/
    SingleInstanceGuard.*               Per-user QLocalServer IPC with ACK handshake
    GlobalHotkey.*, HotkeyDialog.*      Win32 RegisterHotKey & configurable shortcut dialog
    ExplorerSelection.*                 Win32/COM Explorer tabs, Desktop, rename/typing guard, Run key
    TrayController.*                    System tray icon, menu, preview toggle
scripts/
  build.ps1                             Builds Debug/Release with VS 2022 MSVC & runs CTest
  generate_icon.ps1                     Generates multi-resolution src/app/quickview.ico
  package.ps1                           Stages bundle via windeployqt, smoke-tests, builds installer
  update.ps1                            One-command rebuild, test, in-place upgrade, and tray relaunch
installer/
  QuickGlance.iss                       Inno Setup 6 installer script
tests/
  stage1_tests.cpp .. stage8_tests.cpp  Automated Qt Test verification suites
```

---

## Developer Prerequisites

- Windows 10/11 (x64)
- Visual Studio 2022 Build Tools (MSVC 14.4x, CMake, Ninja, Windows 10/11 SDK, bundled `vcpkg`)
- Qt 6.8.3 MSVC 2022 64-bit (`qtbase`, `qtsvg`, `qtimageformats`, `qtmultimedia`, `qttools`) at `C:\Qt\6.8.3\msvc2022_64`
- `vcpkg` manifest dependencies (`libmupdf`) built from [vcpkg.json](vcpkg.json) into `C:\vcpkg_qv\installed\x64-windows`
- `QXlsx v1.5.1.1` (automatically fetched by CMake `FetchContent`)
- LibreOffice (optional runtime dependency for `.ppt`/`.pptx` conversion and Stage 7 tests)
- Inno Setup 6 (`ISCC.exe`) for building the installer

---

## Build, Test & Package

```powershell
# Build Release and run all 8 automated test suites
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Release -RunTests

# Build standalone windeployqt bundle + clean-PATH smoke test + Inno Setup installer
powershell -ExecutionPolicy Bypass -File scripts\package.ps1

# One-command rebuild + test + repackage + silent in-place upgrade + relaunch in tray
powershell -ExecutionPolicy Bypass -File scripts\update.ps1
```

Outputs:
- Executable: `build\Release\bin\QuickGlance.exe`
- Standalone folder: `dist\QuickGlance\`
- Installer: `dist\QuickGlance-Setup-1.0.0-x64.exe`

### Clean-PC Checklist
- [ ] Run `QuickGlance-Setup-1.0.0-x64.exe` on a Windows 10/11 PC without Qt or Visual Studio.
- [ ] Confirm **Open with** lists QuickGlance for PDF, JPG, PNG, WEBP, BMP, TIFF, MP4, MKV, AVI, MOV, XLSX, CSV, DOC, DOCX, PPT, PPTX.
- [ ] Double-click a file set to open with QuickGlance and confirm it opens cleanly (and a second double-click reuses the running instance).
- [ ] With QuickGlance in the tray, press `Ctrl+Space` on a selected file in Explorer (including a secondary tab) and on the Desktop; verify `Esc` / hotkey closes it and renaming (`F2`) ignores it.
- [ ] Open a `.pptx` without LibreOffice installed and confirm the helpful missing-LibreOffice message appears.
