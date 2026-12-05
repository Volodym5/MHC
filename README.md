# MHC — Mega Hack Patcher

MHC is a native Windows desktop application for installing and updating the
**Mega Hack** Geode mod in **Geometry Dash**. It ships as a single self-contained
executable with a hand-drawn interface: no installer, no bundled runtime, and no
third-party UI framework.

Everything is written directly against Win32 and GDI+: the window, the controls,
the animations, the folder browser and the notifications are all custom-drawn.

## What it does

- Finds the Geometry Dash install automatically — Steam library folders first,
  then a bounded drive scan, then the directory containing the game executable.
  A folder can also be chosen manually or dropped onto the window.
- Fetches the available Geode builds from the Mega Hack service.
- Downloads the selected build, applies the DLL byte patches, rewrites
  `mod.json`, verifies the resulting archive, and writes the license file.
- Installs to the game's Geode `mods` directory, even when the chosen folder is
  the game root or the `geode` folder itself.
- Reports the result with a non-blocking notification: **PATCHED · VERIFIED**
  when every signature matched, **PATCHED · UNVERIFIED** when the build is still
  installable but one or more signatures did not match, or a blocked state with
  the reason.

The final artifact is written as `<output folder>\absolllute.hackmega.geode`.
The license is written to `%LOCALAPPDATA%\absolllute.megahack\license`.

## Interface

The whole app lives in one compact 800×500 window with a graphite, ivory and
brass palette.

- **Boot screen.** A brass dial with a live progress arc and a wordmark that
  assembles letter by letter. The boot runs on a fixed clock, so it never waits
  on discovery, the build list or the folder index. At handoff the dial opens
  into the menu as a rounded aperture, and the controls arrive inside it.
- **Patch signal.** The instrument at the top shows the current state word, a
  short stage line, a live waveform and a segmented scale. Height, wavelength
  and speed morph between states (idle, scanning, patching, success, error)
  instead of switching abruptly.
- **Form.** A path field with a breadcrumb display and a validity rim, a version
  stepper with inline arrows and a build count, and one icon-led action button.
- **Folder browser.** A custom in-app browser instead of the shell dialog.
  Folders are enumerated on a worker thread, stale navigations are cancelled,
  only visible rows are painted, and the current folder is indexed during the
  intro so the first open is instant. It supports the mouse, wheel, arrow keys,
  Home/End, PageUp/PageDown, Enter, Backspace, Esc and type-ahead, plus a
  draggable scroll thumb and a recent-folder cache.
- **Notifications.** Results slide in at the top right without dimming or
  blocking the window. They retire on their own after a few seconds, pause while
  the pointer is over them, and fold away on close.

## Design

- **Native only.** Win32 window, GDI+ drawing, WinHTTP networking. No Qt,
  ImGui, Electron, web view or other UI toolkit.
- **Self-contained.** The build statically links the C++ runtime, so the app is
  a single `.exe` with no redistributable to install.
- **Responsive.** Network work, archive work and folder enumeration run off the
  UI thread; the interface stays interactive while they finish.
- **Display-aware.** The manifest opts into per-monitor DPI v2, and the layout
  scales from the window's DPI.
- **Calm at rest.** Motion is paced by the desktop refresh through `DwmFlush`.
  When the window is idle or unfocused the frame clock relaxes, and a still-frame
  cache avoids re-shaping text and gradients that cannot have changed.

## Build

### Requirements

- Windows 10 or later (x64).
- One of:
  - Visual Studio 2019 or 2022 with **Desktop development with C++**.
  - MinGW-w64 with `g++` on `PATH`.
  - CMake 3.16+ with a compatible toolchain.

### MSVC

```bat
build.bat
```

Uses the static CRT and produces `MHC.exe` in the repository root.

### MinGW

```bat
build_mingw.bat
```

Produces a statically linked `MHC.exe` in the repository root.

### CMake

```bat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

The target is `MHC`; the output executable is `MHC.exe`.

## Runtime

Only Windows system components are used: WinHTTP, bcrypt, comctl32, shell32,
ole32, uxtheme, GDI+ and dwmapi. There is nothing to install and no external
files are required next to the executable.

## Project layout

| Path | Purpose |
| --- | --- |
| `src/main.cpp` | Window, frame clock, layout, painting and input |
| `src/gfx.*` | GDI+ helpers, theme and drawing primitives |
| `src/widgets.*` | Text field and animated dropdown |
| `src/gdfinder.*` | Geometry Dash install discovery |
| `src/http.*` | WinHTTP requests with redirect and size rules |
| `src/json.*` | Minimal JSON parser and writer |
| `src/zip.*` | Archive reading, entry verification and writing |
| `src/patch.*` | DLL byte patches and `mod.json` rewrite |
| `src/worker.*` | Build-list fetch and download/patch/install pipeline |
| `src/license.*` | License file writing |
| `src/common.*` | Shared types, paths and string helpers |
| `app.rc`, `app.manifest`, `app.ico` | Resources |
| `build.bat`, `build_mingw.bat`, `CMakeLists.txt` | Build entry points |

## Behavior notes

- Downloaded archives are checked entry by entry (declared size and CRC32)
  before any patching. Entries are capped at 256 MiB.
- HTTPS requests may follow redirects but cannot be downgraded to HTTP. A
  response body is capped at 256 MiB.
- Rapid clicks are treated as fresh presses, including the double-click messages
  Windows synthesizes for fast repeated clicks.
- A dropped folder or file is resolved once, at drop time; a file resolves to
  its containing folder.
- The folder browser uses `FindFirstFileExW` with `FIND_FIRST_EX_LARGE_FETCH`
  (falling back to `FindFirstFileW`), sorts off the UI thread, and paints only
  the rows on screen. Volume labels are queried only for fixed drives, so empty
  removable bays and dead network mappings never block a probe.
- The output archive stores entries uncompressed. It is larger than the
  downloaded archive, but it is a fully valid zip/geode file.
- Intentionally not included: auto-updater, settings, themes and a source
  viewer.
