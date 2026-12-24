#include "sources.h"

void SensorsInit() {
    LoadIdentity();
}

void SensorsDevicesChanged() {
    ResetCounters();
    InvalidateGpu();
}

void SensorsShutdown() {
    CloseSharedMemory();
    ResetCounters();
}

void SensorsSample(Snapshot* out) {
    *out = {};
    SampleSharedMemory(*out);
    ApplyIdentity(*out);
    SampleCounters(*out);

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
        out->ramTotalOk = true;
        out->ramTotalBytes = ms.ullTotalPhys;
        if (!out->ramUsedMb.ok) {
            ULONGLONG used = ms.ullTotalPhys - ms.ullAvailPhys;
            out->ramUsedMb = OptVal((float)(used / (1024.0 * 1024.0)));
        }
    }
}

static void WriteReading(FILE* f, const wchar_t* key, OptF value) {
    if (value.ok) fwprintf(f, L"%s=%.1f\n", key, value.v);
    else fwprintf(f, L"%s=N/A\n", key);
}

bool SensorsDump(const wchar_t* path, const Snapshot* s) {
    FILE* f = NULL;
    if (_wfopen_s(&f, path, L"w, ccs=UTF-8") != 0 || !f) return false;
    fwprintf(f, L"mahmOk=%d rtssOk=%d gpu=%S\n", s->mahmOk ? 1 : 0, s->rtssOk ? 1 : 0, s->gpuName);
    WriteReading(f, L"gpuTemp", s->gpuTemp);
    WriteReading(f, L"gpuLoad", s->gpuLoad);
    WriteReading(f, L"gpuMemMb", s->gpuMemMb);
    WriteReading(f, L"gpuPower", s->gpuPower);
    WriteReading(f, L"gpuCoreClock", s->gpuCoreClock);
    WriteReading(f, L"gpuMemClock", s->gpuMemClock);
    WriteReading(f, L"cpuLoad", s->cpuLoad);
    WriteReading(f, L"cpuTemp", s->cpuTemp);
    WriteReading(f, L"cpuPower", s->cpuPower);
    WriteReading(f, L"cpuClock", s->cpuClock);
    WriteReading(f, L"ramUsedMb", s->ramUsedMb);
    if (s->ramTotalOk)
        fwprintf(f, L"ramTotalBytes=%llu\n", s->ramTotalBytes);
    else
        fwprintf(f, L"ramTotalBytes=N/A\n");
    if (s->vramTotalOk)
        fwprintf(f, L"vramTotalBytes=%llu\n", s->vramTotalBytes);
    else
        fwprintf(f, L"vramTotalBytes=N/A\n");
    WriteReading(f, L"fps", {s->fpsOk, s->fps});
    WriteReading(f, L"low1", {s->fpsLowOk, s->fpsLow});
    if (s->fpsOk) fwprintf(f, L"app=%S\n", s->rtssApp);
    fwprintf(f, L"cpuName=%s cores=%d threads=%d\n", s->cpuName, s->cpuCores, s->cpuThreads);
    fwprintf(f, L"ramName=%s type=%s mtps=%d channels=%d width=%d\n",
             s->ramName, s->ramType, s->ramMtps, s->ramChannels, s->ramWidthBits);
    WriteReading(f, L"ramBandwidthGBs", s->ramBandwidthGBs);
    fwprintf(f, L"gpuBusBits=%d\n", s->gpuBusBits);
    WriteReading(f, L"gpuBandwidthGBs", s->gpuBandwidthGBs);
    fwprintf(f, L"diskName=%s\n", s->diskName[0] ? s->diskName : L"N/A");
    WriteReading(f, L"diskUtil", s->diskUtil);
    WriteReading(f, L"diskTemp", s->diskTemp);
    if (s->diskTotalOk) fwprintf(f, L"diskTotalBytes=%llu\n", s->diskTotalBytes);
    else fwprintf(f, L"diskTotalBytes=N/A\n");
    if (s->diskFreeOk) fwprintf(f, L"diskFreeBytes=%llu\n", s->diskFreeBytes);
    else fwprintf(f, L"diskFreeBytes=N/A\n");
    WriteReading(f, L"diskBandwidthGBs", DiskLinkBandwidth());
    fwprintf(f, L"netName=%s\n", s->netName[0] ? s->netName : L"N/A");
    WriteReading(f, L"netUtil", s->netUtil);
    WriteReading(f, L"netLinkGbps", s->netLinkGbps);
    WriteReading(f, L"netRateMBs", s->netRateMBs);
    const bool ok = !ferror(f);
    return fclose(f) == 0 && ok;
}
