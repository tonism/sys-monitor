#include "layout.h"

int FixedClientHeight(UINT dpi, bool fps) {
    int header = fps ? DpiScale(kHudHeader, dpi) : 0;
    return header + DpiScale(kChipH, dpi) * 2 + DpiScale(kHudMargin, dpi);
}

void History::push(const LayoutText& text) {
    for (int i = 0; i < kMetricCount; ++i) levels[i][head] = text.chips[i].level;
    head = (head + 1) % kHistLen;
    if (count < kHistLen) ++count;
}

static float Level(OptF reading) {
    if (!reading.ok || !(reading.v >= 0)) return kMissing;
    return reading.v > 100 ? 100 : reading.v;
}

static void Load(Chip& chip, OptF percent) {
    chip.level = Level(percent);
    if (chip.level < 0) {
        wcscpy_s(chip.value, L"N/A");
        return;
    }
    swprintf_s(chip.value, L"%d", RoundPct(chip.level));
    wcscpy_s(chip.unit, L"%");
}

// Keep one decimal below 10, but never round 9.99 to the wider "10.0".
template<size_t N>
static void Quantity(wchar_t (&dst)[N], OptF value, const wchar_t* suffix, bool fractional = false) {
    if (!value.ok || !_finite(value.v) || fabsf(value.v) >= 2147483648.0f) {
        wcscpy_s(dst, L"N/A");
        return;
    }
    if (fractional && value.v < 9.95f)
        swprintf_s(dst, L"%.1f%s", roundf(value.v * 10) / 10, suffix);
    else
        swprintf_s(dst, L"%d%s", static_cast<int>(roundf(value.v)), suffix);
}

static ULONGLONG GiB(ULONGLONG bytes) {
    return (bytes >> 30) + ((bytes >> 29) & 1);
}

static void Memory(Chip& chip, OptF usedMb, ULONGLONG total) {
    if (usedMb.ok && usedMb.v >= 0) {
        Quantity(chip.value, OptVal(usedMb.v / 1024), L"", true);
        if (total) chip.level = Level(OptVal(float(usedMb.v * 104857600.0 / double(total))));
    } else {
        wcscpy_s(chip.value, L"N/A");
    }
    if (total) swprintf_s(chip.unit, L"/ %llu GB", GiB(total));
    else wcscpy_s(chip.unit, L"/ N/A");
}

static void Processor(Chip& chip, OptF load, OptF temp, OptF power, OptF clock) {
    Load(chip, load);
    Quantity(chip.specs[0], temp, L"°");
    Quantity(chip.specs[1], power, L"W");
    Quantity(chip.specs[2], clock, L" MHz");
}

void FormatSnapshot(const Snapshot& s, LayoutText& out) {
    out = {};
    Chip& gpu = out.chips[kGpu];
    Chip& cpu = out.chips[kCpu];
    Chip& ram = out.chips[kRam];
    Chip& vram = out.chips[kVram];
    Chip& disk = out.chips[kDisk];
    Chip& net = out.chips[kNet];
    Processor(gpu, s.gpuLoad, s.gpuTemp, s.gpuPower, s.gpuCoreClock);
    Processor(cpu, s.cpuLoad, s.cpuTemp, s.cpuPower, s.cpuClock);

    Memory(vram, s.gpuMemMb, s.vramTotalOk ? s.vramTotalBytes : 0);
    Quantity(vram.specs[0], s.gpuBandwidthGBs, L" GB/s", true);
    Quantity(vram.specs[1], s.gpuMemClock, L" MHz");
    Memory(ram, s.ramUsedMb, s.ramTotalOk ? s.ramTotalBytes : 0);
    if (s.ramType[0] && s.ramMtps > 0) swprintf_s(ram.specs[0], L"%s-%d", s.ramType, s.ramMtps);
    else wcscpy_s(ram.specs[0], s.ramType[0] ? s.ramType : L"N/A");
    Quantity(ram.specs[1], s.ramBandwidthGBs, L" GB/s", true);

    Load(disk, s.diskUtil);
    Quantity(disk.specs[0], s.diskTemp, L"°");
    if (s.diskTotalOk && s.diskTotalBytes) swprintf_s(disk.specs[1], L"%llu GB", GiB(s.diskTotalBytes));
    else wcscpy_s(disk.specs[1], L"N/A");
    if (s.diskFreeOk) swprintf_s(disk.specs[2], L"%llu GB free", GiB(s.diskFreeBytes));
    else wcscpy_s(disk.specs[2], L"N/A");

    Load(net, s.netUtil);
    Quantity(net.specs[0], s.netRateMBs, L" MB/s", true);
    Quantity(net.specs[1], s.netLinkGbps, L" Gb/s", true);

    MultiByteToWideChar(CP_ACP, 0, s.gpuName, -1, gpu.name, _countof(gpu.name));
    wcscpy_s(cpu.name, s.cpuName);
    wcscpy_s(ram.name, s.ramName);
    wcscpy_s(disk.name, s.diskName);
    wcscpy_s(net.name, s.netName);
    if (s.fpsOk) {
        Quantity(out.headerFps, OptVal(s.fps), L" FPS");
        wchar_t low[16];
        Quantity(low, {s.fpsLowOk, s.fpsLow}, s.fpsLowOk ? L" FPS" : L"");
        swprintf_s(out.headerLow, L"%s 1%%", low);
    }

    wchar_t ramPct[16], vramPct[16];
    Quantity(ramPct, {ram.level >= 0, ram.level}, L"%");
    Quantity(vramPct, {vram.level >= 0, vram.level}, L"%");
    _snwprintf_s(out.tooltip, _TRUNCATE,
                 L"sys-monitor — CPU %s%s · GPU %s%s %s · RAM %s (%s %s) · VRAM %s (%s %s)",
                 cpu.value, cpu.unit, gpu.value, gpu.unit, gpu.specs[0],
                 ramPct, ram.value, ram.unit, vramPct, vram.value, vram.unit);
}
