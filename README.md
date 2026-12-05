# Mega Hack Patcher (native C++)

A native Win32 port of `mega.py`. No Qt, no ImGui, no third-party libraries.

## What it does

- Automatically finds the Geometry Dash install (Steam libraries first, then a
  bounded drive scan, then the folder containing the executable).
- Fetches the available Geode versions from the Mega Hack API.
- Downloads the selected version, applies the four DLL byte patches, rewrites
  `mod.json`, verifies the output archive, and writes the license file. If the
  chosen folder is the game root or `geode`, the archive is still written to
  `geode/mods`. A build that does not match every signature is still installed,
  and the result toast shows an amber `PATCHED · UNVERIFIED` warning instead of
  the green verified state.
- Compact custom-drawn graphite UI (GDI+): a live patch-signal instrument with
  a state word, waveform, numeric reading and segmented scale, plus a
  breadcrumb path field with a clear validity rim, a version stepper with
  inline arrows and a build count, and one icon-led **Install Mega Hack**
  action. The canvas behind it is a clean, static graphite gradient with a
  hairline silhouette — no ambient pattern or animation, so the controls stay
  the only thing moving.
  The build menu also carries a keyboard
  cursor: arrow keys, Home /
  End and PageUp / PageDown move a visible focus row, the list scrolls with
  soft edge masks, and the field pulses while the build list is fetched.
  If that fetch fails, the field becomes **Retry build list**, the status line
  reads "Build list offline — retrying", and the install action becomes
  **Retry builds**; the app keeps retrying in the background (3 s, 6 s, then
  every 12 s) without freezing the animation. Preflight notices such as a
  missing folder or an empty build list never leave the instrument in FAULT.
  Spring motion, focus underlines, and a result notification. Results arrive as
  a compact toast docked to the top-right: a verdict rail, a closed seal ring
  whose glyph says the outcome at a glance (check when verified, exclamation
  when the patch landed but signatures did not fully match, cross when blocked),
  a short state label and title, and a single action. It slides in from the edge
  without dimming or blocking the window, retires on its own after a few seconds
  (a hairline at its bottom edge shows the time left), pauses while the pointer
  is on it, and folds away on close.
- Folder selection is an in-app browser, not the shell dialog: the panel
  resolves in place over a dimmed backdrop from the **Browse** button and
  dismisses with the same quick dissolve on confirm or cancel. Folders and drives are
  enumerated on a worker thread and stale results are discarded, so huge,
  network or removable locations never stall hover, scrolling or typing. Only
  the visible rows are painted and the header count is read in constant time,
  so a 3000-folder directory scrolls as cheaply as a small one. The header
  counts the folders or drives in view, and each row carries a quiet enter
  chevron. Click a folder to highlight it, click it again (or double-click) to
  enter it; the scroll thumb can be dragged. Arrow keys / Home / End /
  PageUp / PageDown / Enter / Backspace / Esc and the wheel all work, typing a
  name jumps to the first matching folder (repeating a letter cycles through
  matches). A folder that exists but cannot be read says "Can't open this
  folder" instead of pretending it is empty, and **Use folder** stays disabled
  there. The folder the app opens on is indexed once during the startup intro,
  so the first **Browse** opens with its rows already in place, and a small
  recent-folder cache makes revisits paint in the same frame instead of
  starting another read. Only one folder level is ever enumerated, on a worker
  thread; a navigation that is superseded is cancelled, so rapid clicks never
  pile up parallel walks. The sheet slides up into place over 200 ms while the
  backdrop dims: the plate is opaque almost at once and then simply travels, so
  the motion stays continuous through the whole entrance instead of easing to a
  standstill, and two layers of legible text never overlap. While anything is
  moving, each frame is built just behind the display's refresh instead of being
  woken by a timer that drifts against it, so the entrance advances at the
  panel's own rate rather than slipping a refresh at a time, and the travel is
  sub-pixel instead of snapped to whole pixels, which removes the stepping that
  slow movement otherwise shows on a fast display. The sheet's text is drawn
  with one antialiasing mode for the whole entrance -- grayscale grid-fit, which
  keeps ClearType's exact advance widths -- so nothing re-fits or changes size
  when the sheet settles. It closes by rising away on a shorter clock. Input is
  never gated on the animation -- a row clicked on the first frame registers --
  and a click on **Browse** while the sheet is leaving catches it and reopens
  it. A folder dragged onto the window becomes the target; dropping a file uses
  its folder.
- Launch opens on a short boot screen inside the same window: a brass dial with
  sixty ticks, a sweeping progress arc and a live head, a hairline reticle, the
  wordmark assembling letter by letter. A segmented scale with a live head
  carries the percentage instead of a loading bar, with no checklist copy,
  stage labels or progress captions. The boot runs on a fixed, predicted clock
  (about one second) rather than waiting for discovery, the build fetch or the
  folder index; anything still in flight keeps resolving behind the menu, which
  is already interactive. At the scheduled handoff the dial opens as a rounded
  brass aperture that grows into the menu.
  Inside it, each element is first drawn as a glowing rounded outline whose
  bright head traces the perimeter; the outline then dissolves as the real
  surface, label and content fade into place, so the line becomes the element.
  The outlines lead the form controls in a top-to-bottom stagger, and the
  loader lettering lifts and clears before the menu copy appears so the two
  never double-expose. Input is held until the menu is mostly revealed, so
  early clicks cannot hit invisible controls.

Intentionally left out: auto-updater, settings, themes, source viewer.

## Build

- **MSVC:** run `build.bat` (static CRT, produces `MHC.exe`).
- **MinGW:** run `build_mingw.bat`.
- **CMake:** `cmake -S . -B build && cmake --build build --config Release`

## Runtime

Only Windows system DLLs are used (WinHTTP, bcrypt, comctl32, shell32, ole32,
uxtheme, GDI+, dwmapi). There is nothing to install.

## Notes

- The frame clock uses a high-resolution waitable timer paced with `DwmFlush`,
  so motion tracks the desktop refresh rate instead of a coarse 15 ms timer.
  When the window is inactive and nothing is moving it falls back to a slow
  clock and restores the fast one on the first input, so the idle app stops
  waking the CPU every 7 ms.
- Rapid clicks are treated as fresh presses, including the double-click
  messages Windows substitutes for fast repeated clicks.
- A dropped folder or file is resolved on the UI thread only once, at drop
  time; the rest of the path handling stays unchanged.
- The folder browser uses `FindFirstFileExW` with `FIND_FIRST_EX_LARGE_FETCH`
  (falling back to `FindFirstFileW`), sorts off the UI thread and repaints only
  the rows on screen. Volume labels are queried only for fixed drives; empty
  removable bays and dead network mappings keep a generic name instead of
  blocking a probe.
- Downloaded archives are checked entry by entry (declared size and CRC32)
  before any patching, and entries are capped at 256 MiB. HTTPS requests may
  follow redirects but cannot be downgraded to HTTP, and a response body is
  capped at 256 MiB.
- Output: `<output folder>\absolllute.hackmega.geode`.
- License: `%LOCALAPPDATA%\absolllute.megahack\license` (same as the Python script).
- The output archive stores entries uncompressed, so it is larger than the
  downloaded archive but is a fully valid zip/geode file.
