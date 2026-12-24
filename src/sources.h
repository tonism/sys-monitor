#pragma once
#include "sensors.h"

// Private sensor backends. Only sensors.cpp orchestrates the polling cycle.
void LoadIdentity();
void ApplyIdentity(Snapshot& s);
void InvalidateGpu();

void SampleCounters(Snapshot& s);
void ResetCounters();
OptF DiskLinkBandwidth();

void SampleSharedMemory(Snapshot& s);
void CloseSharedMemory();

// The decoders also accept in-memory fixtures, without either producer running.
bool DecodeMahm(const BYTE* view, size_t length, Snapshot& s, DWORD& timestamp);
bool DecodeRtss(const BYTE* view, size_t length, DWORD foreground, DWORD now, Snapshot& s);

inline void TrimCopyAtoW(wchar_t* dst, int capacity, const char* src) {
    while (*src == ' ') ++src;
    dst[0] = 0;
    if (!MultiByteToWideChar(CP_ACP, 0, src, -1, dst, capacity)) {
        dst[0] = 0;
        return;
    }
    size_t n = wcslen(dst);
    while (n && (dst[n - 1] == L' ' || dst[n - 1] == L'\t')) dst[--n] = 0;
}
