#include "sources.h"
#include <string_view>

// Keep a read-only view, not a second open handle. Retry absent producers slowly.
struct Mapping {
    const BYTE* data;
    size_t length;
    DWORD lastAttempt;

    bool open(const wchar_t* name) {
        if (data) return true;
        DWORD now = GetTickCount();
        if (lastAttempt && now - lastAttempt < 5000) return false;
        lastAttempt = now;
        HANDLE handle = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
        if (!handle) return false;
        data = static_cast<const BYTE*>(MapViewOfFile(handle, FILE_MAP_READ, 0, 0, 0));
        CloseHandle(handle);
        if (!data) return false;
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(data, &info, sizeof(info)) || info.State != MEM_COMMIT) {
            close();
            return false;
        }
        length = info.RegionSize;
        return true;
    }

    void close() {
        if (data) UnmapViewOfFile(data);
        data = nullptr;
        length = 0;
    }
};

static Mapping mahm, rtss;
static DWORD lastTimestamp, lastChange;
static bool haveTimestamp;

// MAHM v2 uses a 32-bit timestamp, including in a 64-bit reader.
struct MahmHeader {
    DWORD dwSignature;
    DWORD dwVersion;
    DWORD dwHeaderSize;
    DWORD dwNumEntries;
    DWORD dwEntrySize;
    DWORD time;
    DWORD dwNumGpuEntries;
    DWORD dwGpuEntrySize;
};
static_assert(sizeof(MahmHeader) == 32);

static const DWORD kMahmSig = 0x4D41484D;
static const DWORD kRtssSig = 0x52545353;

static bool Fits(size_t length, size_t offset, DWORD count, DWORD stride) {
    return offset <= length && stride && count <= (length - offset) / stride;
}

// Five 260-byte strings precede the reading. Only the first string is its name.
static constexpr size_t kNameBytes = 260;
static constexpr size_t kValueOffset = 5 * kNameBytes;

static OptF ReadValue(const BYTE* entry) {
    float value;
    memcpy(&value, entry + kValueOffset, sizeof(value));
    // Missing channels use FLT_MAX. Keep invalid values out of integer formatting too.
    if (!_finite(value) || fabsf(value) >= 2147483648.0f) return OptNone();
    return OptVal(value);
}

static void ReadChannels(const BYTE* view, const MahmHeader& h, Snapshot& s) {
    const BYTE* entries = view + h.dwHeaderSize;
    const BYTE* gpus = entries + size_t(h.dwNumEntries) * h.dwEntrySize;
    char prefix[16]{};
    for (DWORD i = 0; i < h.dwNumGpuEntries; ++i) {
        const char* id = reinterpret_cast<const char*>(gpus + size_t(i) * h.dwGpuEntrySize);
        const char* name = id + 2 * kNameBytes;
        if (_strnicmp(name, "NVIDIA ", 7) && _strnicmp(id, "VEN_10DE", 8)) continue;
        strncpy_s(s.gpuName, name, _TRUNCATE);
        sprintf_s(prefix, "GPU%lu ", i + 1);
        break;
    }

    // CPU/RAM readings remain useful even when no supported GPU is present.
    const std::string_view gpu(prefix);
    for (DWORD i = 0; i < h.dwNumEntries; ++i) {
        const BYTE* entry = entries + size_t(i) * h.dwEntrySize;
        const char* raw = reinterpret_cast<const char*>(entry);
        std::string_view name(raw, strnlen_s(raw, kNameBytes));
        if (name == "CPU temperature") s.cpuTemp = ReadValue(entry);
        else if (name == "CPU usage") s.cpuLoad = ReadValue(entry);
        else if (name == "CPU clock") s.cpuClock = ReadValue(entry);
        else if (name == "CPU power") s.cpuPower = ReadValue(entry);
        else if (name == "RAM usage") s.ramUsedMb = ReadValue(entry);
        else if (!gpu.empty()) {
            if (name.substr(0, gpu.size()) == gpu) name.remove_prefix(gpu.size());
            else if (h.dwNumGpuEntries == 1 && name.substr(0, 4) == "GPU ") name.remove_prefix(4);
            else continue;
            if (name == "temperature") s.gpuTemp = ReadValue(entry);
            else if (name == "usage") s.gpuLoad = ReadValue(entry);
            else if (name == "memory usage") s.gpuMemMb = ReadValue(entry);
            else if (name == "power") s.gpuPower = ReadValue(entry);
            else if (name == "core clock") s.gpuCoreClock = ReadValue(entry);
            else if (name == "memory clock") s.gpuMemClock = ReadValue(entry);
        }
    }
}

bool DecodeMahm(const BYTE* view, size_t length, Snapshot& s, DWORD& timestamp) {
    if (length < sizeof(MahmHeader)) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        MahmHeader h;
        memcpy(&h, view, sizeof(h));
        if (h.dwSignature != kMahmSig || h.dwVersion < 0x20000 ||
            h.dwHeaderSize < sizeof(h) || h.dwEntrySize < kValueOffset + sizeof(float) ||
            !h.dwNumEntries || h.dwNumEntries > 1024 ||
            !Fits(length, h.dwHeaderSize, h.dwNumEntries, h.dwEntrySize)) return false;
        const size_t gpuOffset = h.dwHeaderSize + size_t(h.dwNumEntries) * h.dwEntrySize;
        if (h.dwNumGpuEntries &&
            (h.dwNumGpuEntries > 32 || h.dwGpuEntrySize < 3 * kNameBytes ||
             !Fits(length, gpuOffset, h.dwNumGpuEntries, h.dwGpuEntrySize))) return false;

        Snapshot sample{};
        ReadChannels(view, h, sample);
        MemoryBarrier();
        // A producer update during the scan invalidates the entire pass.
        if (memcmp(view, &h, sizeof(h)) != 0) continue;
        timestamp = h.time;
        sample.mahmOk = true;
        s = sample;
        return true;
    }
    return false;
}

static DWORD ReadDw(const BYTE* p, DWORD off) {
    DWORD v;
    memcpy(&v, p + off, 4);
    return v;
}

static bool RtssEntryValid(const BYTE* e, DWORD now) {
    DWORD pid = ReadDw(e, 0);
    DWORD flags = ReadDw(e, 264);
    DWORD time1 = ReadDw(e, 272);
    if (pid == 0 || time1 == 0) return false;
    if (now - time1 > 2000) return false;
    DWORD api = flags & 0xFFFF;
    return api >= 1 && api <= 0x0A;
}

// RTSS fills dwStatFramerate1Dot0PercentLow only while a benchmark is recording.
// During normal play the recent frame times are still in the v2.5 ring buffer.
static bool RtssLowFromFrametimes(const BYTE* e, DWORD entrySize, float* low) {
    if (entrySize < 5028) return false;
    DWORD frames[1024];
    memcpy(frames, e + 924, sizeof(frames));
    DWORD n = 0;
    unsigned long long total = 0;
    for (DWORD i = 0; i < 1024; ++i) {
        if (!frames[i]) continue;
        frames[n++] = frames[i];
        total += frames[i];
    }
    // One percent of a shorter window is just the slowest frame.
    if (n < 100 || total < 100) return false;
    for (DWORD i = 1; i < n; ++i) {
        DWORD value = frames[i];
        DWORD j = i;
        while (j && frames[j - 1] < value) {
            frames[j] = frames[j - 1];
            --j;
        }
        frames[j] = value;
    }
    // RTSS integral percentile: the frame that pushes the slowest frames past 1% of total time.
    unsigned long long budget = total / 100;
    unsigned long long seen = 0;
    DWORD boundary = 0;
    for (DWORD i = 0; i < n && !boundary; ++i) {
        if (seen + frames[i] > budget) boundary = frames[i];
        seen += frames[i];
    }
    if (!boundary) return false;
    float v = 1000000.0f / float(boundary);
    if (v > 0 && v < 1000) { *low = v; return true; }
    return false;
}

static bool RtssFpsFromEntry(const BYTE* e, DWORD entrySize, DWORD version, float* fps) {
    DWORD time0 = ReadDw(e, 268);
    DWORD time1 = ReadDw(e, 272);
    DWORD frames = ReadDw(e, 276);
    float v = 0;
    if (version >= 0x00020005 && entrySize >= 5028) {
        DWORD raw = ReadDw(e, 5024);
        if (raw) v = raw / 10.0f;
    }
    DWORD elapsed = time1 - time0;
    if (v <= 0 && elapsed)
        v = 1000.0f * (float)frames / (float)elapsed;
    if (v > 0 && v < 1000) { *fps = v; return true; }
    return false;
}

bool DecodeRtss(const BYTE* view, size_t length, DWORD foreground, DWORD now, Snapshot& s) {
    if (length < 32 || ReadDw(view, 0) != kRtssSig) return false;
    const DWORD version = ReadDw(view, 4);
    const DWORD stride = ReadDw(view, 8);
    const DWORD offset = ReadDw(view, 12);
    const DWORD count = ReadDw(view, 16);
    if (version < 0x20000 || stride < 284 || offset < 32 || !count || count > 1024 ||
        !Fits(length, offset, count, stride)) return false;
    s.rtssOk = true;
    const BYTE* entries = view + offset;
    const BYTE* chosen = nullptr;
    if (foreground) {
        for (DWORD i = 0; i < count; ++i) {
            const BYTE* entry = entries + size_t(i) * stride;
            if (ReadDw(entry, 0) == foreground && RtssEntryValid(entry, now)) {
                chosen = entry;
                break;
            }
        }
    }
    // The active application index was added to the v2.16 header.
    if (!chosen && version >= 0x20010 && offset >= 68) {
        DWORD i = ReadDw(view, 64);
        if (i < count) {
            const BYTE* entry = entries + size_t(i) * stride;
            if (RtssEntryValid(entry, now)) chosen = entry;
        }
    }
    if (!chosen || !RtssFpsFromEntry(chosen, stride, version, &s.fps)) return true;
    s.fpsOk = true;
    strncpy_s(s.rtssApp, reinterpret_cast<const char*>(chosen + 4), _TRUNCATE);
    // The LARGE_INTEGER fields preceding the 1% low are 8-byte aligned.
    // dwStatCount is non-zero only while RTSS is recording benchmark statistics.
    if (version >= 0x2000D && stride >= 9180 && ReadDw(chosen, 300)) {
        float low = ReadDw(chosen, 9176) / 10.0f;
        if (low > 0 && low < 1000) {
            s.fpsLowOk = true;
            s.fpsLow = low;
        }
    }
    if (!s.fpsLowOk && version >= 0x20005)
        s.fpsLowOk = RtssLowFromFrametimes(chosen, stride, &s.fpsLow);
    return true;
}

void SampleSharedMemory(Snapshot& s) {
    if (mahm.open(L"MAHMSharedMemory")) {
        DWORD timestamp = 0;
        if (!DecodeMahm(mahm.data, mahm.length, s, timestamp)) {
            mahm.close();
        } else if (!haveTimestamp || timestamp != lastTimestamp) {
            haveTimestamp = true;
            lastTimestamp = timestamp;
            lastChange = GetTickCount();
        } else if (GetTickCount() - lastChange > 3000) {
            s = {};
            mahm.close();
        }
    }
    if (rtss.open(L"RTSSSharedMemoryV2")) {
        DWORD pid = 0;
        HWND foreground = GetForegroundWindow();
        if (foreground) GetWindowThreadProcessId(foreground, &pid);
        if (!DecodeRtss(rtss.data, rtss.length, pid, GetTickCount(), s)) rtss.close();
    }
}

void CloseSharedMemory() {
    mahm.close();
    rtss.close();
    mahm = {};
    rtss = {};
    haveTimestamp = false;
}
