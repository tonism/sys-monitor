# sys-monitor — native Windows resource HUD (build specification)

This document is the complete brief for building the project. It is written so
that a builder with **no other context** — no conversation history, no prior
files — can implement it correctly on the target machine. Where a fact was
verified live on the machine, the document says so. If a fact in this spec
ever conflicts with what the builder observes live, trust the live machine,
note the discrepancy, and fix the spec.

Project folder: `C:\Projects\sys-monitor` (this folder). The builder works
only here. Do not touch any other project on the machine.

---

## 1. What and why

### 1.1 The product

A tiny, dark, borderless desktop HUD for Windows 11 that shows the handful of
hardware metrics that matter for local-LLM benchmarking and gaming: GPU
temperature, GPU load, VRAM used/total, GPU power, CPU load, CPU temperature,
CPU power, RAM used/total, and framerate (when a 3D app is presenting).
That is the whole product. It lives in the tray, floats above the desktop,
and is draggable and resizable.

### 1.2 Why it exists

The user runs local LLM benchmarks on an NVIDIA RTX 4000 SFF Ada and records
per-configuration results into a spreadsheet. The columns measured per run are
exactly: GPU temperature, GPU usage, GPU memory, GPU power, CPU usage, RAM
usage, framerate. The current stand-in is Windows Task Manager's Performance
GPU page. It is a poor fit:

- It spends most of its area on Copy / Video Encode / Video Decode and
  "Shared GPU memory" — numbers that are not measured and not wanted.
- It has no GPU power and no CPU temperature.
- It is a large app window that cannot sit in the remaining strip of a
  split screen.

MSI Afterburner + RTSS are already installed and running, and already show
the right sensors (including in the OSD). The HUD reads those same sensors
**read-only** through shared memory and presents them compactly. It must not
change Afterburner or RTSS in any way.

### 1.3 The working setup the HUD must fit

- One monitor, 2560×1440, 100% DPI (96). The user splits the screen roughly
  2:1 (wide pane + narrow pane) and uses Windows Snap (Win+←/→, drag to
  screen edge). The HUD must adapt from ~600 px wide down to ~150 px, and
  grow taller for a two-row / expanded layout.
- Windows 11 26H2, build 26300.
- Hardware: NVIDIA RTX 4000 SFF Ada 20 GB (70 W, passive cooling, no aux
  power), AMD Ryzen 5 7600X3D with an idle AMD iGPU used only for display,
  32 GB DDR5. The iGPU's sensors must be ignored everywhere.
- MSI Afterburner + RTSS (version 7.3.5.28314) run continuously. Their
  shared-memory versions on this machine were verified live: MAHM
  `0x00020000`, RTSS `0x00020015` (v2.21).

---

## 2. Deliverable, environment, hard constraints

### 2.1 Deliverable

- One native executable, `sys-monitor.exe`, plus an optional
  `sys-monitor.ini` next to it. No installer, no service, no driver, no
  background agent of any kind. The program does nothing except show the HUD
  and its tray icon, and it must never restart or manage other processes.
- Sources in `src/`, build outputs in `build/` (git-ignored), build steps
  documented in `README.md`, and a final commit in this repo.

### 2.2 Environment (verified)

- MSVC 14.44.35207 Build Tools at
  `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`
  (enter with `VC\Auxiliary\Build\vcvars64.bat`).
- Windows SDK 10.0.26100.0. CMake is installed.
- Build as x64 Release, C++17 or later, static CRT (`/MT`), Unicode.
  Manifest: PerMonitorV2 DPI awareness.

### 2.3 Hard constraints

- **Pure Win32 C++ only.** No .NET, Electron, Node, WebView2, Python, or any
  other runtime. No assembly required. Rendering: GDI+ or Direct2D/DirectWrite
  (plus DWM for corners/dark mode) is fine; keep it as simple as possible.
- **Read-only sensor access.** Never write to MSI Afterburner or RTSS shared
  memory, never edit their configs, profiles, OSD items, or any other files
  of theirs. Never modify the registry except the single optional Run key
  described in §3.5 (and only when the user toggles it).
- **No admin.** The program must launch and run as the standard user. Do not
  reboot the machine. Do not enable "Start with Windows" by default and
  never enable it without an explicit user action in the tray menu.
- **Size/perf targets.** Exe ≤ ~150 KB (soft target; report the actual
  number). Working set as low as practical — single-digit MB, aim < 10 MB
  steady-state. ~0% CPU at idle: sample at 1 Hz, repaint only when the
  displayed values change, update the tray icon only when a displayed
  integer changes.
- Do not spawn external processes in the sampling loop (in particular, do
  not shell out to `nvidia-smi` every second). No network access.

---

## 3. User experience

### 3.1 Window and look

- Borderless top-level popup window. **No title bar, no taskbar button,
  no Alt-Tab entry.** Create with
  `WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX` and
  `WS_EX_TOOLWINDOW` (add `WS_EX_TOPMOST` when pinned). Handle
  `WM_NCCALCSIZE` so the whole window is client area. The thick frame is
  required so Windows Snap (Win+←/→, drag-to-edge) works; verify live that
  `WS_EX_TOOLWINDOW` does not break snapping on this machine — if it does,
  keep a normal top-level window and remove its taskbar button with
  `ITaskbarList::DeleteTab` instead. Intercept `SC_MINIMIZE` and hide to
  tray instead of minimizing.
- **Dark mode by nature only.** No light theme, no theme switch. Rounded
  corners (DWM `DWMWA_WINDOW_CORNER_PREFERENCE` = `DWMWCP_ROUND`), dark
  mode attribute (`DWMWA_USE_IMMERSIVE_DARK_MODE`), hairline border, and a
  near-black charcoal glass background (approx. `#101214` at ~92% opacity,
  or an equivalent DWM backdrop). Legible over any desktop background.
- Tabular numerals, muted labels, restrained data colors (approximate):
  GPU green `#4CD98B`, VRAM violet `#A78BFA`, CPU amber `#F5A623`, RAM
  cyan `#4FC3F7`, FPS and primary text `#E8EAED`, muted `#9AA0A6`, warning
  `#FF6B6B`. Font: Segoe UI / Segoe UI Variable, 13–14 DIP, semibold for
  values, normal for labels/units. Double-buffered painting; no flicker
  while resizing or when values change.
- Default placement on first launch: **640 × 34 logical px**, top-right of
  the primary monitor's work area with a 12 px margin, topmost on,
  click-through off. Always start visible (do not persist visibility).

### 3.2 Direct manipulation and the top-right buttons

- **Drag the background to move** (`WM_NCHITTEST` → `HTCAPTION` on empty
  areas). **Drag edges/corners to resize** with ~6 px invisible hit zones
  and the correct cursors. Minimum size **150 × 28 logical px** (scale by
  DPI). The button cluster and tray icon are not drag targets.
- **Small glyph buttons overlaid at the top-right** (no reserved title bar
  row, no layout shift): pin (always-on-top), click-through, hide
  (hide to tray), close (exit). Glyphs 14–16 px with hit targets of at
  least 22 × 22 px, 4 px inset from the top-right corner, in that
  left-to-right order. Subtle by default (~35% opacity), more visible on
  hover over the window and full opacity over a button. The cluster may
  overlay the last characters of the text; at rest it is faint enough to
  read through. Do not reserve horizontal space for it.
- **Click-through mode** makes the window ignore all mouse input
  (`WS_EX_TRANSPARENT`, plus `WS_EX_LAYERED` if needed). The HUD keeps
  updating. The buttons become unreachable while click-through is on —
  it is toggled back only via the tray menu or the global hotkey (§3.4).
  Persist the click-through state.
- Pin toggles `HWND_TOPMOST` via `SetWindowPos` (`SWP_NOMOVE |
  SWP_NOSIZE | SWP_NOACTIVATE`). Persist it.

### 3.3 Tray icon — live 2×2 numeric grid

The tray icon is a miniature live readout, not a logo:

- **Layout (2×2):** row 1: CPU load % | RAM usage %; row 2: GPU load % |
  VRAM usage %. VRAM usage = used / total dedicated VRAM.
- **At 16×16 (100% scaling), render crisp custom pixel numerals** — a
  3×5 pixel glyph font, two digits per cell, zero-padded (`07`, not ` 7`).
  Values are whole percents rounded to nearest, capped at **99** (100%
  displays as `99` in the icon; the tooltip shows the exact value).
  Exact 16×16 pixel map: left cell columns `0–6` (digit 1 at x 0–2,
  gap x 3, digit 2 at x 4–6); gap columns `7–8`; right cell columns
  `9–15` (digit 1 at x 9–11, gap x 12, digit 2 at x 13–15). Top row
  y `2–6`, gap y `7–8`, bottom row y `9–13` (2 px top and bottom
  margins). Dark tile background (full dark square or rounded; digits at
  the edges must stay visible). Digit colors: CPU amber, RAM cyan, GPU
  green, VRAM violet.
  3×5 glyphs (rows top→bottom, `1` = pixel on):
  - `0`: 111 101 101 101 111
  - `1`: 010 110 010 010 111
  - `2`: 111 001 111 100 111
  - `3`: 111 001 011 001 111
  - `4`: 101 101 111 001 001
  - `5`: 111 100 111 001 111
  - `6`: 111 100 111 101 111
  - `7`: 111 001 001 010 010
  - `8`: 111 101 111 101 111
  - `9`: 111 101 111 001 111
- **Higher-DPI tray icons** (20/24/32 px at 125/150/200%): re-render the
  same pixel grid scaled to the actual small-icon size
  (`GetSystemMetricsForDpi(SM_CXSMICON, ...)`), snapping glyph strokes to
  whole pixels (no font rasterization, no antialiasing). Regenerate on
  `WM_DPICHANGED` and on `WM_SETTINGCHANGE`, and re-add the icon when
  Explorer restarts (handle the `TaskbarCreated` message).
- Update the icon **only when a displayed integer changes** (and the
  tooltip only when its text changes).
- **Tooltip** (128-char `NIF_TIP`): exact values, e.g.
  `sys-monitor — CPU 30% · GPU 98% 66°C · RAM 39% (12.4/32 GB) ·
  VRAM 41% (8.2/20 GB)`. Percentages here are exact (100% stays 100%).
- **Left-click** toggles HUD visibility. **Right-click** opens a menu:
  Show/Hide, Always on top (checked state), Click-through (checked
  state), Start with Windows (checked state, **off by default** — writes
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` value
  `sys-monitor` = quoted exe path, only on toggle), Reset position
  (restore the §3.1 default rect, keep other settings), Quit.
  The tray icon must remain while the HUD is hidden; only Quit exits.

### 3.4 Global hotkeys (defaults; configurable)

- `Ctrl+Alt+H` — toggle HUD show/hide.
- `Ctrl+Alt+C` — toggle click-through.
- Register with `RegisterHotKey`. If a hotkey fails to register, continue
  silently (the tray menu still works). Configurable in
  `sys-monitor.ini` (`[hotkeys]`); an empty value disables that hotkey.
  Do not register any other hotkeys.

### 3.5 Persistence — `sys-monitor.ini`

- Single INI file, `sys-monitor.ini` beside the exe (portable). If the
  exe directory is not writable, fall back to
  `%APPDATA%\sys-monitor\sys-monitor.ini`. Missing keys use defaults.
  Write on `WM_EXITSIZEMOVE`, on state toggles (topmost, click-through,
  autostart, reset), and on quit; debounce writes (≤ 500 ms).
- Schema:

  ```ini
  [window]
  x=...          ; physical pixels, saved rect
  y=...
  w=640          ; logical px at 96 DPI
  h=34

  [general]
  poll_hz=1      ; 0.5 to 2.0, default 1
  trim_order=fps,cpu_power,cpu_temp,ram,cpu_usage,gpu_power

  [hotkeys]
  toggle=Ctrl+Alt+H
  clickthrough=Ctrl+Alt+C
  ```

  Topmost and click-through states are saved too (under `[window]` as
  `topmost=1` / `clickthrough=0`). Visibility is **not** persisted — the
  HUD always starts visible.
- On load, clamp the saved rect so at least 80 × 24 px stays visible on
  some monitor's work area; if the rect is fully off-screen, fall back to
  the §3.1 default. Re-clamp on `WM_DISPLAYCHANGE`. Never lose the window
  off-screen after a resolution or display change.

---

## 4. Metrics, formatting, responsive layout

### 4.1 The metric set and its exact display

One-line strip (full width, full metric set), using `°` (U+00B0),
`·` (U+00B7), `—` (U+2014) for missing values:

```
GPU 66° 98% 8.2/20G 68W · CPU 30% 54° 46W · RAM 12.4/32G · 41 FPS
```

| Metric | Display | Rules |
|---|---|---|
| GPU temperature | `66°` | integer °C, rounded |
| GPU load | `98%` | integer %, rounded |
| VRAM | `8.2/20G` | used / total, GiB, one decimal for used, whole GiB for total |
| GPU power | `68W` | integer W, rounded |
| CPU load | `30%` | integer %, rounded |
| CPU temperature | `54°` | integer °C, rounded |
| CPU power | `46W` | integer W, rounded |
| RAM | `12.4/32G` | used / total, GiB, one decimal for used, whole GiB for total |
| FPS | `41 FPS` | integer; **only** when a valid foreground 3D app is presenting (see §6) |

- Group order is fixed: `GPU <temp> <load> <vram> <power> · CPU <load>
  <temp> <power> · RAM <used>/<total> · <fps> FPS`.
- Missing sensor value → show `—` in that slot (e.g. `GPU — 98% — —`),
  except FPS, which is **omitted entirely** when absent (no dangling
  separator). RAM is computed from the OS when Afterburner is absent, so
  it normally never shows `—`. Never show `0 FPS`.
- Tabular numerals everywhere; do not re-measure/reflow the whole string
  on every tick in a way that flickers — repaint only when the formatted
  string actually changes.

### 4.2 Width tiers — fit engine, not fixed strings

The window must reflow live on resize (`WM_SIZE`) and in Windows Snap /
Win+←/→ and the user's 2:1 split. Do not clip text: the layout engine
measures the real font at the current width and drops metrics in the
trim order until the string fits. The tiers below are the expected
outcomes at default font/padding (10–12 px horizontal padding); the
fit engine is authoritative.

Trim order (drop first → drop last): **FPS → CPU power → CPU temp →
RAM → CPU usage → GPU power**. GPU temperature, GPU load and VRAM are
the core and are **never dropped**. The order is configurable
(`[general] trim_order`).

| Width (logical px) | Tier | Expected contents |
|---|---|---|
| ≥ 560 | Full | `GPU 66° 98% 8.2/20G 68W · CPU 30% 54° 46W · RAM 12.4/32G · 41 FPS` |
| 380–559 | Wide | drop FPS and CPU power: `GPU 66° 98% 8.2/20G 68W · CPU 30% 54° · RAM 12.4/32G` |
| 260–379 | Compact | also drop CPU temp and RAM: `GPU 66° 98% 8.2/20G 68W · CPU 30%` |
| 150–259 | GPU essentials | `GPU 66° 98% 8.2/20G` |
| < 150 | — | width clamps to 150 |

### 4.3 Height tiers

| Height (logical px) | Layout |
|---|---|
| 28–44 | Single strip, vertically centered (as in §4.1). |
| 46–74 | Two-row grid. Row 1: GPU group (`GPU 66° 98% 8.2/20G 68W`). Row 2: CPU group + RAM + FPS (`CPU 30% 54° 46W · RAM 12.4/32G · 41 FPS`). Same trim rules, applied per row; two rows mean more metrics fit at narrower widths. |
| ≥ 80 | Expanded: header strip with the primary metrics, plus **sparklines for GPU load % and VRAM %** (last 60 samples at 1 Hz, 0–100% auto-scale, green/violet), plus extra metrics as space allows: GPU core clock (MHz), GPU memory clock (MHz), GPU fan (%), CPU clock (MHz). At narrow widths the extra metrics wrap below; still never clip. |

Height clamps at a minimum of 28 logical px. Reflow must happen during
live resize drags, not only after release.

### 4.4 Sampling cadence

Default 1 Hz (`poll_hz`, configurable 0.5–2.0). Each tick: read sensors,
push to the history ring buffer, format strings, and repaint only if the
formatted output changed. While the window is hidden, still sample (the
tray icon stays live) but skip painting. No continuous animation timers;
hover opacity changes may use a short (~100–150 ms) one-shot transition
only while hovering.

---

## 5. Data source 1 — MSI Afterburner shared memory (primary)

This is the authoritative source for GPU temperature/load/VRAM/power,
CPU temperature/load/power/clock, and RAM usage. All facts below were
verified live on the target machine. The SDK header is installed at
`C:\Program Files (x86)\MSI Afterburner\SDK\Include\MAHMSharedMemory.h`
— use it as reference, but vendor minimal struct definitions in `src/`
so the build does not depend on an absolute path.

### 5.1 Access

- `OpenFileMappingW(FILE_MAP_READ, FALSE, L"MAHMSharedMemory")` — the
  name has **no** `Local\` prefix. Verified to open with read-only access
  as the standard user, no admin.
- `MapViewOfFile(handle, FILE_MAP_READ, 0, 0, 0)` to map the whole
  section. Read-only: never write, never set any flags.
- If the open or map fails, retry opening every 5 s and keep running.
  If the signature becomes invalid or the header `time` is unchanged for
  > 3 s across samples, treat all MAHM sensors as stale (display `—`)
  and retry the handle. On Afterburner restart the mapping disappears
  and reappears — the retry loop must recover without a HUD restart.
- Read a consistent snapshot: read the header `time`, copy the needed
  fields, re-read `time`; if it changed, retry once.

### 5.2 Structures (verified sizes and offsets)

Header (`MAHM_SHARED_MEMORY_HEADER`, 32 bytes):

| Offset | Field | Live value |
|---|---|---|
| 0 | `dwSignature` | `'MAHM'` = `0x4D41484D` |
| 4 | `dwVersion` | `0x00020000` (v2.0) |
| 8 | `dwHeaderSize` | 32 |
| 12 | `dwNumEntries` | 77 |
| 16 | `dwEntrySize` | 1324 |
| 20 | `time` (32-bit epoch seconds) | updates ~1 Hz |
| 24 | `dwNumGpuEntries` | 2 |
| 28 | `dwGpuEntrySize` | 1304 |

Entries follow the header immediately, then the GPU entries. Entry
(`MAHM_SHARED_MEMORY_ENTRY`, 1324 bytes): five `char[260]` fields in
order — `szSrcName`, `szSrcUnits`, `szLocalizedSrcName`,
`szLocalizedSrcUnits`, `szRecommendedFormat` — then:

| Offset | Field |
|---|---|
| 1300 | `float data` (current value) |
| 1304 | `float minLimit` |
| 1308 | `float maxLimit` |
| 1312 | `DWORD dwFlags` |
| 1316 | `DWORD dwGpu` (index into the GPU entry array; `0xFFFFFFFF` = global) |
| 1320 | `DWORD dwSrcId` (monitoring source ID, e.g. `0x00000030` = GPU usage) |

GPU entry (`MAHM_SHARED_MEMORY_GPU_ENTRY`, 1304 bytes): five `char[260]`
fields — `szGpuId`, `szFamily`, `szDevice`, `szDriver`, `szBios` — then
`DWORD dwMemAmount` at offset 1300. **On this machine `dwMemAmount`
reads 0; never use it.** Validate `dwSignature == 'MAHM'`,
`dwVersion >= 0x00020000`, and that `dwHeaderSize` / `dwEntrySize` /
`dwGpuEntrySize` are at least the sizes above, with sanity caps on
entry counts (e.g. ≤ 1024) before indexing.

### 5.3 Which GPU is which

Live GPU entries:

- `[0]` `VEN_1002&DEV_164E&...`, device `AMD Radeon(TM) Graphics` — the
  idle iGPU. **Ignore all its sensors** (names start with `GPU1 `).
- `[1]` `VEN_10DE&DEV_27B0&...`, device `NVIDIA RTX 4000 SFF Ada
  Generation` — the target. Its sensors are named `GPU2 ...` and carry
  `dwGpu == 1`.

Do not hardcode `GPU2`: select the GPU entry whose `szDevice` starts
with `NVIDIA ` (or whose `szGpuId` starts with `VEN_10DE`), derive the
sensor prefix from its array index (`GPU<index+1> `), and look sensors
up by name. Rebuild the mapping if the GPU entry list changes.

### 5.4 Sensor names (exact strings, live values illustrative)

| Name | Units | Example |
|---|---|---|
| `GPU2 temperature` | °C | 35 |
| `GPU2 usage` | % | 13 |
| `GPU2 memory usage` | MB | 1747 |
| `GPU2 power` | W | 18.4 |
| `GPU2 core clock` | MHz | 210 |
| `GPU2 memory clock` | MHz | 810 |
| `GPU2 fan speed` | % | 30 |
| `GPU2 temp limit` / `GPU2 power limit` / `GPU2 voltage limit` / `GPU2 no load limit` | (0/1) | optional warning accent in expanded mode |
| `CPU temperature` | °C | 71.9 |
| `CPU usage` | % | 12.3 |
| `CPU clock` | MHz | 4650 |
| `CPU power` | W | 33.9 |
| `RAM usage` | MB | 12392 |
| `Framerate` | FPS | **do not use** — reads a `3.4e38` sentinel when no 3D app is presenting; FPS comes from RTSS (§6) |

Notes: `CPU1 temperature` … `CPU12 temperature` are duplicates of the
package sensor — use only `CPU temperature`. `dwGpu` for CPU/RAM
sensors is `0xFFFFFFFF` (global) except `RAM usage`, which reads 0 —
match by name, not by `dwGpu`.

### 5.5 Totals — do NOT use the MAHM limits

The `minLimit`/`maxLimit` fields in MAHM are stale/wrong on this
machine: `GPU2 memory usage` shows `maxLimit = 8192` (the card has
20 GB) and `RAM usage` shows `maxLimit = 16384` (the machine has
32 GB). Get totals from the OS instead:

- **RAM total:** `GlobalMemoryStatusEx().ullTotalPhys` (32 GB).
  Used RAM = MAHM `RAM usage` (MB). Fallback when Afterburner is
  absent: used = `ullTotalPhys - ullAvailPhys`.
- **VRAM total:** DXGI. Enumerate adapters with
  `CreateDXGIFactory1` → `EnumAdapters1`, match `VendorId == 0x10DE`
  and `DeviceId == 0x27B0` (or a description containing
  `NVIDIA RTX 4000 SFF Ada`), and take `DedicatedVideoMemory`.
  Display it as whole GiB (expect `20G`; `nvidia-smi` reports 20475 MiB
  usable). Query once at startup and refresh on `WM_DISPLAYCHANGE` —
  never per sample. If DXGI fails, fall back to a 20 GB constant for
  this machine.

---

## 6. Data source 2 — RTSS shared memory (framerate)

FPS is the only metric from RTSS. Reference header (installed, use as
reference only): `C:\Program Files (x86)\RivaTuner Statistics
Server\SDK\Include\RTSSSharedMemory.h`. Vendor the minimal definitions
needed; never write to this memory (in particular, never touch
`dwBusy` or any OSD fields).

- Open with `OpenFileMappingW(FILE_MAP_READ, FALSE,
  L"RTSSSharedMemoryV2")`; map with `MapViewOfFile(FILE_MAP_READ, 0, 0,
  0)`. Validate `dwSignature == 'RTSS'` (`0x52545353`) and
  `dwVersion >= 0x00020000`. Live: version `0x00020015` (v2.21).
  Retry the handle periodically if it disappears; never crash if RTSS
  is absent — FPS is simply unavailable.
- Header fields (offsets): `dwVersion` @ 4, `dwAppEntrySize` @ 8
  (live 12416), `dwAppArrOffset` @ 12 (live 2396256), `dwAppArrSize`
  @ 16 (live 256), `dwLastForegroundApp` @ 64 (v2.16+; live 2),
  `dwLastForegroundAppProcessID` @ 68. Always use these header values
  for array layout — never hardcode the array offset.
- App entry fields (offsets from entry start): `dwProcessID` @ 0,
  `szName[260]` @ 4, `dwFlags` @ 264, `dwTime0` @ 268, `dwTime1` @ 272,
  `dwFrames` @ 276, `dwFrameTime` @ 280, `dwStatFrameTimeBufFramerate`
  @ 5024 (v2.5+).
- **Selection:** prefer the entry whose `dwProcessID` equals the
  foreground window's PID (`GetWindowThreadProcessId(GetForegroundWindow())`);
  otherwise use the `dwLastForegroundApp` index. An entry is valid only
  if all hold: `dwProcessID != 0`; `dwTime1 != 0`;
  `GetTickCount() - dwTime1 <= 2000` (fresh); `(dwFlags & 0xFFFF)` is
  a 3D API (1–0x0A: OpenGL / Direct3D 8–12 / Vulkan — this rejects
  `DesktopOverlayHost` and other non-3D processes, whose flags are
  `0x10000` and whose times are 0).
- **Value:** `dwStatFrameTimeBufFramerate / 10.0f` (the same formula
  RTSS's own OverlayDataProvider uses). If that field is 0, fall back
  to `1000.0f * dwFrames / (dwTime1 - dwTime0)` when `dwTime1 >
  dwTime0`. Sanity-check: result > 0 and < 1000. Otherwise FPS is
  absent — omit the metric. Never display `0 FPS` and never show the
  MAHM `Framerate` sentinel.

### 6.1 Optional NVML fallback (only if Afterburner is absent)

If MAHM is unavailable, a dynamically-loaded `nvml.dll` (`LoadLibrary`,
no process spawning) may provide GPU temperature/load/memory/power
only. CPU temperature/power and clocks stay `—`. This fallback is
optional; the `—` behavior in §4.1 is acceptable without it. Do not
shell out to `nvidia-smi`.

---

## 7. Implementation guidance

### 7.1 Suggested structure

```
src/
  main.cpp          window, message loop, tray, hotkeys, config wiring
  config.{h,cpp}    INI load/save, clamping, defaults
  sensors_mahm.{h,cpp}  MAHM mapping, GPU selection, sensor lookup
  sensors_rtss.{h,cpp}  RTSS mapping, foreground-app FPS selection
  layout.{h,cpp}    metric set, formatting, tier/fit engine, sparklines
  render.{h,cpp}    GDI+/D2D painting, rounded glass, top-right buttons
  trayicon.{h,cpp}  3x5 pixel-numeral icon, tooltip, tray menu
CMakeLists.txt
build.cmd
```

### 7.2 Build

`build.cmd` should enter `vcvars64.bat`, then run CMake and build a
Release x64 build (e.g. `cmake -S . -B build -A x64
-DCMAKE_BUILD_TYPE=Release` followed by `cmake --build build`; switch
to the NMake generator if the VS generator is unavailable with
BuildTools). Static CRT (`/MT`), Unicode, `/utf-8`, subsystem WINDOWS.
Link only OS libraries (`user32`, `gdi32`, `gdiplus` or `d2d1`/`dwrite`,
`shell32`, `dwmapi`, `dxgi`, `advapi32` if needed). No external
packages, no NuGet, no vcpkg.

### 7.3 Diagnostics and tests (recommended)

- `sys-monitor.exe --self-test` — runs headless checks (3×5 glyph table,
  width/height tier selection at 150/260/380/560 px and 28/46/80 px,
  formatting of sample values, clamp-to-work-area) and writes results
  to `sys-monitor-selftest.txt` beside the exe, exiting 0 on pass.
  Build this from the same layout/format modules used by the GUI.
- `sys-monitor.exe --dump-sensors <path>` — reads one live snapshot
  (all matched MAHM sensors, RTSS FPS decision, RAM/VRAM totals) and
  writes a plain-text report, then exits. This is the fastest way to
  verify §5/§6 without UI automation. These flags are diagnostics only
  and must not change normal GUI behavior.

### 7.4 Performance discipline

- No heap allocations in the sampling hot loop; reuse buffers.
- Repaint only when the formatted string (or sparkline history) changed.
- Tray icon: rebuild the bitmap only when a displayed integer changed.
- Keep GDI/USER handle counts stable; no leaks across hours of use.
- No animations except the brief hover transition (§4.4).

---

## 8. Acceptance checklist

Verify on the target machine with Afterburner and RTSS running,
2560×1440 at 100% DPI, as the standard user.

**Build**
- [ ] `build.cmd` builds cleanly from a fresh `build/`; single
      `sys-monitor.exe`, no admin, no installer.
- [ ] Report the actual exe size and steady-state working set after
      5 minutes idle; CPU time over 60 s idle is ~0%; GDI/USER handle
      counts stable over 10 minutes.

**Data correctness**
- [ ] HUD values match Afterburner (OSD or its monitoring view) and
      `nvidia-smi`: GPU temp/load/VRAM/power, CPU load/temp/power,
      RAM. VRAM total shows `20G`, RAM total shows `32G`.
- [ ] The AMD iGPU never appears anywhere (no `GPU1` data, no second
      GPU group).
- [ ] Stopping Afterburner: HUD keeps running, sensors show `—`,
      RAM still works from the OS; restarting Afterburner restores the
      values without restarting the HUD.

**Framerate**
- [ ] With a 3D game/app foreground, FPS appears and tracks. When the
      game is alt-tabbed away or closed, FPS disappears (never `0`,
      never a huge sentinel).
- [ ] With only desktop apps (Explorer, browsers), no FPS is shown.

**Layout / responsiveness**
- [ ] At 640×34: full strip `GPU 66° 98% 8.2/20G 68W · CPU 30% 54°
      46W · RAM 12.4/32G · 41 FPS` (values live). Narrow to 500, 320,
      200 px: tiers drop per §4.2, nothing clips. Grow height to 60:
      two-row grid. Grow to 100: sparklines for GPU load and VRAM plus
      extra metrics.
- [ ] Drag background to move; drag edges/corners to resize; minimum
      150×28. Win+← / Win+→ and drag-to-edge snap work. Works in the
      2:1 split arrangement. Reflow is live during a resize drag.

**Interaction**
- [ ] Top-right buttons appear subtly, brighten on hover; pin toggles
      topmost; click-through makes the window click-through (clicks hit
      windows behind it) and is undone only via tray menu or
      `Ctrl+Alt+C`; hide sends to tray and tray left-click restores;
      close exits.
- [ ] Hotkeys `Ctrl+Alt+H` and `Ctrl+Alt+C` work (or fail gracefully
      if taken).
- [ ] Position, size, topmost and click-through persist across
      restart. After changing resolution, the window stays on-screen.

**Tray**
- [ ] 16×16 icon is a crisp 2×2 grid of two-digit numbers
      (CPU/RAM over GPU/VRAM), updates only when a displayed integer
      changes, caps 100% at `99`. Tooltip shows exact values.
- [ ] Right-click menu: Show/Hide, Always on top, Click-through,
      Start with Windows (off by default — verify it stays off unless
      toggled, and that toggling writes/removes only the Run value),
      Reset position, Quit. Icon reappears after Explorer restart.

**Restrictions audit**
- [ ] No Afterburner/RTSS config, profile or OSD file was modified;
      no admin was used; no reboot; autostart off by default; no
      processes spawned in the sampling loop; no network calls.

---

## 9. Out of scope for v1

- Benchmark capture hotkey / clipboard export (possible v2).
- Settings window or GUI editor (INI file + tray menu is enough).
- Multiple independent instances, network/disk charts, light theme,
  charts beyond the expanded sparklines, localization.
- Any changes to Afterburner/RTSS configs or OSD items; installer,
  service, driver, or in-game overlay injection; fan/power control.

---

## 10. Reference facts (verified on the machine, Dec 2026)

- Windows 11 26H2 build 26300, 2560×1440, 100% DPI. MSVC
  14.44.35207 Build Tools, Windows SDK 10.0.26100.0, CMake present.
- GPU: NVIDIA RTX 4000 SFF Ada Generation, 20 GB, 70 W, passive.
  PCI `VEN_10DE&DEV_27B0`. `nvidia-smi` reports 20475 MiB total.
- CPU: AMD Ryzen 5 7600X3D; iGPU `AMD Radeon(TM) Graphics`
  `VEN_1002&DEV_164E` (display only, idle). RAM: 32 GB DDR5.
- Afterburner installed at `C:\Program Files (x86)\MSI Afterburner`
  (SDK header: `SDK\Include\MAHMSharedMemory.h`); RTSS 7.3.5.28314
  at `C:\Program Files (x86)\RivaTuner Statistics Server` (SDK header:
  `SDK\Include\RTSSSharedMemory.h`). Both run continuously as the
  standard user.
- Live one-sample snapshot (illustrative only — values move): GPU
  35 °C, 13%, 1747 MB, 18.4 W; CPU 71.9 °C, 12.3%, 33.9 W; RAM
  12392 MB; MAHM 77 entries / 2 GPU entries; RTSS header
  `appEntrySize=12416, appArrOffset=2396256, appArrSize=256`.
