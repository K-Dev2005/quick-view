# QuickView

A fast, lightweight, offline native Windows 10/11 desktop app inspired by macOS **Preview** and **Quick Look**.

- **View:** PDFs, images, videos, Excel spreadsheets (`.xlsx`), and PowerPoint presentations (`.ppt`, `.pptx`).
- **Light editing:** PDFs (annotate, sign, rearrange pages) and images (crop, rotate, resize, convert) with undo/redo.
- **Explorer preview:** Global keyboard shortcut (`Ctrl+Shift+Space`) straight from File Explorer or the Desktop.
- **Priorities:** Never damage files, stay stable, be fast, look clean. Fully offline with zero telemetry.

---

## Current Status

**Stage 1 — Project Setup & Main Window with File Opening**
- C++20 / Qt 6 Widgets / CMake / MSVC 2022 project scaffold.
- Common `IViewer` interface (`src/viewers/IViewer.h`) and extension-based `ViewerRegistry`.
- Clean main window with welcome screen, Open dialog (`Ctrl+O`), Open Recent menu, drag-and-drop, CLI file argument, and safe handling for missing/unreadable/folder/unsupported paths (including non-English Unicode filenames).
- Viewers for PDF, Image, Video, Excel, and PowerPoint are registered and ready to be implemented in Stages 2–7.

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
- Optional / later stages:
  - MuPDF (Stages 2 & 4)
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
2. [ ] PDF viewing (MuPDF)
3. [ ] Images (view, rotate, crop, resize, convert)
4. [ ] PDF editing and undo/redo
5. [ ] Video playback (Qt Multimedia)
6. [ ] Excel `.xlsx` read-only viewer (QXlsx)
7. [ ] PowerPoint read-only preview (headless LibreOffice)
8. [ ] Explorer preview (tray, global hotkey, COM selection)
9. [ ] Packaging with `windeployqt` and installer
