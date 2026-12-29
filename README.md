# sys-monitor

A small, read-only resource monitor for Windows 11 x64. It shows GPU, VRAM, CPU, RAM, disk and network use in a resizable desktop window and four live bars in the notification area.

![sys-monitor HUD](docs/hud.png)

Run `sys-monitor.exe` as a normal user. The executable needs no separate C++ runtime. It reads MSI Afterburner and RivaTuner Statistics Server (RTSS) shared memory without changing their settings, profiles or on-screen display. It uses local Windows counters and makes no requests to a monitoring service.

## What it shows

The top row shows GPU, CPU and DISK. The bottom row shows VRAM, RAM and NET. Each heading is white and followed by the component name in dark gray, clipped to the section width. The DISK name also stops before the window buttons. Each sample advances the graph by one pixel, newest on the right. A wider window shows more of the last 600 samples. The dark background is visible from launch; gaps mean there was no reading.

The number stays white below 50%, then fades through pure yellow `#FFFF00`, orange `#FFA500` and red `#FF0000` at 100%. Memory heat reflects the percentage used, not the number of gigabytes. The history fill stays grey, and a light line traces its top. Temperature labels are white.

| Row | Value | Specs |
|---|---|---|
| GPU | load | temperature, power, core clock |
| VRAM | used / total | bandwidth, memory clock |
| CPU | load | temperature, power, clock |
| RAM | used / total | type and speed, bandwidth |
| DISK | utilisation | temperature, capacity, free space |
| NET | utilisation | throughput, link speed |

The tray bars show GPU, VRAM, CPU and RAM from left to right. Hover for numbers. An empty track means the reading is missing; the HUD shows `N/A`.

## Data sources and limits

- **CPU and GPU:** enable the relevant hardware monitoring channels in MSI Afterburner. The reader uses the standard English channel names and selects the first NVIDIA GPU in Afterburner. It matches the adapter by model name in DXGI and NVIDIA's optional NVML driver library. Identical GPU models cannot be distinguished by name.
- **Frame rate:** when RTSS reports a recent 3D application, FPS and the 1% low appear above the sections and the window grows for that row. The low uses the RTSS benchmark value while a recording is active, and otherwise the recent frame times RTSS already keeps. It stays `N/A` until that history has at least 100 frames.
- **Memory:** Windows supplies usable RAM and a fallback usage reading. Memory sizes labelled GB use 1,024³ bytes. Bandwidth is an estimated peak, not measured traffic. VRAM uses the maximum memory clock and bus width; RAM uses firmware-reported speed, data width and bank labels as a channel estimate.
- **Disk:** the physical disk containing Windows. Free space covers fixed drive letters located entirely on that disk. Temperature requires a readable NVMe health log.
- **Network:** the first active non-tunnel, non-loopback adapter with a gateway, falling back to the first eligible active adapter. Throughput adds received and sent bytes in decimal MB/s. Utilisation compares that sum with the faster link direction, capped at 100%.

Disk and network rates need two samples. Without Afterburner or RTSS the independent Windows readings still work.

## Use

- Drag the background to move the window.
- Hover a shortened component name to see the full name.
- Drag the left or right edge to change the width, and with it the history length. The height stays fixed.
- The buttons in the top-right corner pin the window on top, snap it while moving or resizing, hide it to the tray, or quit. The app stays in the notification area.
- Left-click the tray icon to show or hide the window.
- Right-click the tray icon for Show/Hide, Always on top, Start with Windows, Reset position, and Quit.

Snap is on by default. While you move or resize, the window snaps to other windows and to the desktop work area. Start with Windows is off until you turn it on.

Position, size, pin and snap are saved in `sys-monitor.ini` next to the exe. If that folder is not writable, the file goes in `%APPDATA%\sys-monitor\`. `poll_hz` sets the sample rate, from 0.5 to 2. The default is 1.

## Build

Install Visual Studio 2022 Build Tools with MSVC x64 and the Windows SDK, plus CMake 3.21 or newer. Close any running copy from `build` before rebuilding.

```bat
build.cmd
ctest --test-dir build -C Release --output-on-failure
```

The executable is written to `build\sys-monitor.exe`.

```bat
build\sys-monitor.exe --self-test
build\sys-monitor.exe --dump-sensors build\sys-monitor-sensors.txt
```

`--self-test` runs the same checks as CTest, writes `sys-monitor-selftest.txt` beside the executable and returns 0 on success. It uses in-memory sensor samples and offscreen drawing, so it does not need Afterburner or RTSS. `--dump-sensors` takes two live samples and exits. Review dumps before sharing: they can include hardware, adapter and application names.

## Code layout

`sensors.cpp` builds a snapshot from the read-only decoders in `shared_memory.cpp`, cached hardware details in `identity.cpp` and Windows counters in `counters.cpp`. `layout.cpp` formats the six readings once per sample. `main.cpp` owns the Win32 message loop and history; `render.cpp` and `trayicon.cpp` consume that data without polling hardware. `snap.cpp` lines the window up with other windows and the desktop. Resizing or showing the HUD does not advance the graphs.
