#include "sources.h"
#include <dxgi.h>

struct Identity {
    wchar_t cpuName[128];
    int cpuCores;
    int cpuThreads;
    wchar_t ramName[128];
    wchar_t ramType[16];
    int ramMtps;
    int ramChannels;
    int ramWidthBits;
};

static Identity g_id;

static const char* SmbiosString(const BYTE* structStart, BYTE structLen, BYTE index, const BYTE* end) {
    if (index == 0) return "";
    const BYTE* p = structStart + structLen;
    for (int n = 1; p < end && *p; ++n) {
        const BYTE* nul = static_cast<const BYTE*>(memchr(p, 0, end - p));
        if (!nul) break;
        if (n == index) return reinterpret_cast<const char*>(p);
        p = nul + 1;
    }
    return "";
}

static const wchar_t* RamTypeName(BYTE t) {
    switch (t) {
    case 0x18: return L"DDR3";
    case 0x1A: return L"DDR4";
    case 0x1E: return L"LPDDR4";
    case 0x22: return L"DDR5";
    case 0x23: return L"LPDDR5";
    default: return L"";
    }
}

static void LoadCpuIdentity() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                      0, KEY_READ, &key) == ERROR_SUCCESS) {
        wchar_t name[128]{};
        DWORD type = 0, size = sizeof(name);
        if (RegQueryValueExW(key, L"ProcessorNameString", NULL, &type, (LPBYTE)name, &size) == ERROR_SUCCESS &&
            type == REG_SZ) {
            name[_countof(name) - 1] = 0;
            wcsncpy_s(g_id.cpuName, name, _TRUNCATE);
            int n = (int)wcslen(g_id.cpuName);
            while (n > 0 && g_id.cpuName[n - 1] == L' ') g_id.cpuName[--n] = 0;
        }
        RegCloseKey(key);
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g_id.cpuThreads = (int)si.dwNumberOfProcessors;
    DWORD len = 0;
    GetLogicalProcessorInformation(NULL, &len);
    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && len) {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION* info = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION*)malloc(len);
        if (info && GetLogicalProcessorInformation(info, &len)) {
            int cores = 0;
            DWORD count = len / sizeof(*info);
            for (DWORD i = 0; i < count; i++)
                if (info[i].Relationship == RelationProcessorCore) cores++;
            g_id.cpuCores = cores;
        }
        free(info);
    }
}

static WORD ReadWord(const BYTE* p) {
    WORD word;
    memcpy(&word, p, sizeof(word));
    return word;
}

static void LoadRamIdentity() {
    DWORD need = GetSystemFirmwareTable('RSMB', 0, NULL, 0);
    if (!need) return;
    BYTE* raw = (BYTE*)malloc(need);
    if (!raw) return;
    if (GetSystemFirmwareTable('RSMB', 0, raw, need) != need) { free(raw); return; }
    if (need < 8) { free(raw); return; }
    DWORD tableLen;
    memcpy(&tableLen, raw + 4, sizeof(tableLen));
    BYTE* table = raw + 8;
    BYTE* end = table + (tableLen < need - 8 ? tableLen : need - 8);

    int channels = 0;
    bool haveBanks = true;
    char banks[8][32];
    memset(banks, 0, sizeof(banks));
    BYTE* p = table;
    while (end - p >= 4) {
        BYTE type = p[0];
        BYTE len = p[1];
        if (len < 4 || len > end - p) break;
        BYTE* next = p + len;
        while (end - next >= 2 && (next[0] || next[1])) ++next;
        if (end - next < 2) break;
        if (type == 17 && len >= 0x15) {
            WORD size = ReadWord(p + 0x0C);
            if (size != 0 && size != 0xFFFF) {
                BYTE strBank = p[0x11];
                const char* bank = SmbiosString(p, len, strBank, next + 1);
                if (!bank[0]) haveBanks = false;
                bool seen = false;
                for (int i = 0; i < channels; i++)
                    if (_stricmp(banks[i], bank) == 0) seen = true;
                if (!seen && channels < 8) {
                    strncpy_s(banks[channels], bank, _TRUNCATE);
                    channels++;
                }
                WORD width = ReadWord(p + 0x0A); // Data width excludes ECC bits.
                if (!g_id.ramWidthBits && width != 0xFFFF) g_id.ramWidthBits = width;
                if (!g_id.ramType[0]) {
                    const wchar_t* tn = RamTypeName(p[0x12]);
                    if (tn[0]) wcsncpy_s(g_id.ramType, tn, _TRUNCATE);
                }
                WORD speed = len >= 0x17 ? ReadWord(p + 0x15) : 0;
                WORD cfg = len >= 0x22 ? ReadWord(p + 0x20) : 0;
                int mt = cfg && cfg != 0xFFFF ? cfg : (speed != 0xFFFF ? speed : 0);
                if (mt > g_id.ramMtps) g_id.ramMtps = mt;
                if (!g_id.ramName[0] && len >= 0x18) {
                    const char* man = SmbiosString(p, len, p[0x17], next + 1);
                    const char* part = len >= 0x1B ? SmbiosString(p, len, p[0x1A], next + 1) : "";
                    char combined[128];
                    if (man[0] && part[0]) _snprintf_s(combined, _TRUNCATE, "%s %s", man, part);
                    else if (part[0]) strncpy_s(combined, part, _TRUNCATE);
                    else strncpy_s(combined, man, _TRUNCATE);
                    TrimCopyAtoW(g_id.ramName, 128, combined);
                }
            }
        }
        p = next + 2;
        if (type == 127) break;
    }
    // SMBIOS bank labels are a channel estimate, not a memory controller reading.
    g_id.ramChannels = haveBanks ? channels : 0;
    free(raw);
}

struct GpuIdentity {
    char name[128];
    ULONGLONG bytes;
    unsigned busBits;
    unsigned maxClockMHz;
    DWORD probedAt;
    bool probed;
};
static GpuIdentity gpu;

static void ReadDxgi(GpuIdentity& device) {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    for (UINT i = 0;; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc{};
        HRESULT result = adapter->GetDesc1(&desc);
        adapter->Release();
        if (FAILED(result) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ||
            desc.VendorId != 0x10DE || !desc.DedicatedVideoMemory) continue;
        char name[128]{};
        if (!WideCharToMultiByte(CP_ACP, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr))
            continue;
        if (device.name[0] && _stricmp(device.name, name)) continue;
        strcpy_s(device.name, name);
        device.bytes = desc.DedicatedVideoMemory;
        break;
    }
    factory->Release();
}

// NVML is an optional part of the display driver. Only probe static properties;
// loading and initialising the driver on each timer tick is expensive.
template<class T>
static T NvmlProc(HMODULE dll, const char* name, const char* legacy = nullptr) {
    FARPROC address = GetProcAddress(dll, name);
    if (!address && legacy) address = GetProcAddress(dll, legacy);
    T function;
    static_assert(sizeof(function) == sizeof(address));
    memcpy(&function, &address, sizeof(function));
    return function;
}

static void ReadNvml(GpuIdentity& device) {
    HMODULE dll = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return;
    struct Memory { ULONGLONG total, free, used; };
    auto init = NvmlProc<int(*)()>(dll, "nvmlInit_v2", "nvmlInit");
    auto shutdown = NvmlProc<int(*)()>(dll, "nvmlShutdown");
    auto count = NvmlProc<int(*)(unsigned*)>(dll, "nvmlDeviceGetCount_v2", "nvmlDeviceGetCount");
    auto handle = NvmlProc<int(*)(unsigned, void**)>(dll, "nvmlDeviceGetHandleByIndex_v2",
                                                     "nvmlDeviceGetHandleByIndex");
    auto name = NvmlProc<int(*)(void*, char*, unsigned)>(dll, "nvmlDeviceGetName");
    auto memory = NvmlProc<int(*)(void*, Memory*)>(dll, "nvmlDeviceGetMemoryInfo");
    auto bus = NvmlProc<int(*)(void*, unsigned*)>(dll, "nvmlDeviceGetMemoryBusWidth");
    auto clock = NvmlProc<int(*)(void*, int, unsigned*)>(dll, "nvmlDeviceGetMaxClockInfo");
    if (init && shutdown && handle && count && name && init() == 0) {
        unsigned n = 0;
        if (count(&n) == 0) {
            for (unsigned i = 0; i < n; ++i) {
                void* dev = nullptr;
                char model[128]{};
                if (handle(i, &dev) || !dev || name(dev, model, sizeof(model))) continue;
                if (device.name[0] && _stricmp(device.name, model)) continue;
                strcpy_s(device.name, model);
                Memory mem{};
                if (!device.bytes && memory && memory(dev, &mem) == 0) device.bytes = mem.total;
                constexpr int memoryClock = 2; // NVML_CLOCK_MEM
                if (bus && bus(dev, &device.busBits)) device.busBits = 0;
                if (clock && clock(dev, memoryClock, &device.maxClockMHz)) device.maxClockMHz = 0;
                break;
            }
        }
        shutdown();
    }
    FreeLibrary(dll);
}

void InvalidateGpu() {
    gpu = {};
}

void LoadIdentity() {
    g_id = {};
    InvalidateGpu();
    LoadCpuIdentity();
    LoadRamIdentity();
}

void ApplyIdentity(Snapshot& s) {
    wcscpy_s(s.cpuName, g_id.cpuName);
    s.cpuCores = g_id.cpuCores;
    s.cpuThreads = g_id.cpuThreads;
    wcscpy_s(s.ramName, g_id.ramName);
    wcscpy_s(s.ramType, g_id.ramType);
    s.ramMtps = g_id.ramMtps;
    s.ramChannels = g_id.ramChannels;
    s.ramWidthBits = g_id.ramWidthBits;
    if (s.ramMtps && s.ramChannels && s.ramWidthBits)
        s.ramBandwidthGBs = OptVal(float(s.ramMtps) * s.ramWidthBits * s.ramChannels / 8000.0f);

    // DXGI, MAHM and NVML need not enumerate adapters in the same order.
    if (!gpu.probed || (s.gpuName[0] && _stricmp(s.gpuName, gpu.name)) ||
        (s.gpuName[0] && !gpu.bytes && GetTickCount() - gpu.probedAt >= 30000)) {
        gpu = {};
        strcpy_s(gpu.name, s.gpuName);
        ReadDxgi(gpu);
        ReadNvml(gpu);
        gpu.probed = true;
        gpu.probedAt = GetTickCount();
    }
    if (!s.gpuName[0]) strcpy_s(s.gpuName, gpu.name);
    s.vramTotalOk = gpu.bytes != 0;
    s.vramTotalBytes = gpu.bytes;
    s.gpuBusBits = static_cast<int>(gpu.busBits);
    // DDR peak in decimal GB/s: two transfers per clock, eight bits per byte.
    if (gpu.maxClockMHz && gpu.busBits)
        s.gpuBandwidthGBs = OptVal(2.0f * gpu.maxClockMHz * gpu.busBits / 8000.0f);
}
