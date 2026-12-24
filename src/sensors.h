#pragma once
#include "common.h"

struct Snapshot {
    OptF gpuTemp, gpuLoad, gpuMemMb, gpuPower;
    OptF gpuCoreClock, gpuMemClock;
    OptF cpuLoad, cpuTemp, cpuPower, cpuClock;
    OptF ramUsedMb;
    bool ramTotalOk;
    unsigned long long ramTotalBytes;
    bool vramTotalOk;
    unsigned long long vramTotalBytes;
    bool fpsOk;
    float fps;
    bool fpsLowOk;
    float fpsLow;
    bool mahmOk;
    bool rtssOk;
    char gpuName[128];
    char rtssApp[128];
    wchar_t cpuName[128];
    int cpuCores;
    int cpuThreads;
    wchar_t ramName[128];
    wchar_t ramType[16];
    int ramMtps;
    int ramChannels;
    int ramWidthBits;
    OptF ramBandwidthGBs;
    int gpuBusBits;
    OptF gpuBandwidthGBs;
    wchar_t diskName[128];
    OptF diskUtil, diskTemp;
    bool diskTotalOk;
    unsigned long long diskTotalBytes;
    bool diskFreeOk;
    unsigned long long diskFreeBytes;
    wchar_t netName[128];
    OptF netUtil;
    OptF netLinkGbps;
    OptF netRateMBs;
};

void SensorsInit();
void SensorsShutdown();
void SensorsDevicesChanged();
void SensorsSample(Snapshot* out);
bool SensorsDump(const wchar_t* path, const Snapshot* s);
