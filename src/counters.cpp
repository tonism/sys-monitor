#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "sources.h"
#include <winioctl.h>
#include <initguid.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devpkey.h>
#include <ntddstor.h>

static const DEVPROPKEY kPciCurrentLinkSpeed = {
    { 0x3ab22e31, 0x8264, 0x4b4e, { 0x9a, 0xf5, 0xa8, 0xd2, 0xd8, 0xe3, 0x3e, 0x62 } }, 9
};
static const DEVPROPKEY kPciCurrentLinkWidth = {
    { 0x3ab22e31, 0x8264, 0x4b4e, { 0x9a, 0xf5, 0xa8, 0xd2, 0xd8, 0xe3, 0x3e, 0x62 } }, 10
};

struct DiskState {
    HANDLE handle;
    int index;
    DWORD lastOpenAttempt;
    bool havePerf;
    LONGLONG lastIdle;
    LONGLONG lastQuery;
    wchar_t name[128];
    bool totalOk;
    unsigned long long totalBytes;
    DEVINST pciDev;
    bool nvme;
    DWORD drives;
    DWORD lastDiscovery;
    bool identified;
};

static DiskState g_disk;

static void CloseDisk() {
    if (g_disk.handle && g_disk.handle != INVALID_HANDLE_VALUE)
        CloseHandle(g_disk.handle);
    g_disk.handle = NULL;
    g_disk.havePerf = false;
}

// A volume spanning multiple physical devices cannot be attributed to a single disk.
static int VolumeDisk(wchar_t drive) {
    wchar_t vol[] = L"\\\\.\\C:";
    vol[4] = drive;
    HANDLE h = CreateFileW(vol, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    alignas(VOLUME_DISK_EXTENTS) BYTE buf[1024];
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0,
                              buf, sizeof(buf), &ret, NULL);
    CloseHandle(h);
    if (!ok || ret < sizeof(VOLUME_DISK_EXTENTS)) return -1;
    auto ext = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(buf);
    DWORD count = ext->NumberOfDiskExtents;
    if (!count || count > (ret - offsetof(VOLUME_DISK_EXTENTS, Extents)) / sizeof(DISK_EXTENT)) return -1;
    for (DWORD i = 1; i < count; ++i)
        if (ext->Extents[i].DiskNumber != ext->Extents[0].DiskNumber) return -1;
    return static_cast<int>(ext->Extents[0].DiskNumber);
}

static bool OpenDisk() {
    DWORD now = GetTickCount();
    if (g_disk.handle && g_disk.handle != INVALID_HANDLE_VALUE) return true;
    if (g_disk.lastOpenAttempt && now - g_disk.lastOpenAttempt < 5000) return false;
    g_disk.lastOpenAttempt = now;
    wchar_t win[MAX_PATH];
    UINT length = GetWindowsDirectoryW(win, MAX_PATH);
    if (length < 2 || length >= MAX_PATH || win[1] != L':') return false;
    g_disk.index = VolumeDisk(win[0]);
    if (g_disk.index < 0) return false;
    wchar_t path[64];
    swprintf_s(path, L"\\\\.\\PhysicalDrive%d", g_disk.index);
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    g_disk.handle = h;
    g_disk.havePerf = false;
    return true;
}

static bool DiskIoctl(DWORD code, void* inBuf, DWORD inSize, void* outBuf, DWORD outSize, DWORD* ret) {
    DWORD n = 0;
    BOOL ok = DeviceIoControl(g_disk.handle, code, inBuf, inSize, outBuf, outSize, &n, NULL);
    if (ret) *ret = n;
    return ok != FALSE;
}

static void LoadDiskIdentity() {
    g_disk.name[0] = 0;
    g_disk.totalOk = false;
    g_disk.totalBytes = 0;
    g_disk.pciDev = 0;
    g_disk.nvme = false;
    alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE descBuf[1024];
    STORAGE_PROPERTY_QUERY query;
    memset(&query, 0, sizeof(query));
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    DWORD ret = 0;
    if (DiskIoctl(IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), descBuf, sizeof(descBuf), &ret) &&
        ret >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        STORAGE_DEVICE_DESCRIPTOR* desc = (STORAGE_DEVICE_DESCRIPTOR*)descBuf;
        g_disk.nvme = desc->BusType == BusTypeNvme;
        if (desc->ProductIdOffset && desc->ProductIdOffset < ret &&
            memchr(descBuf + desc->ProductIdOffset, 0, ret - desc->ProductIdOffset)) {
            const char* product = (const char*)(descBuf + desc->ProductIdOffset);
            TrimCopyAtoW(g_disk.name, 128, product);
        }
    }

    alignas(DISK_GEOMETRY_EX) BYTE geoBuf[256];
    if (DiskIoctl(IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, geoBuf, sizeof(geoBuf), &ret) &&
        ret >= sizeof(DISK_GEOMETRY_EX)) {
        DISK_GEOMETRY_EX* geo = (DISK_GEOMETRY_EX*)geoBuf;
        if (geo->DiskSize.QuadPart > 0) {
            g_disk.totalOk = true;
            g_disk.totalBytes = (unsigned long long)geo->DiskSize.QuadPart;
        }
    }

    g_disk.identified = true;
}

// PCIe negotiation is a diagnostic, not a displayed metric.
static void FindDiskController() {
    HDEVINFO info = SetupDiGetClassDevsW(&GUID_DEVINTERFACE_DISK, NULL, NULL,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE) return;
    SP_DEVICE_INTERFACE_DATA ifc;
    ifc.cbSize = sizeof(ifc);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(info, NULL, &GUID_DEVINTERFACE_DISK, i, &ifc); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(info, &ifc, NULL, 0, &need, NULL);
        if (!need) continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W* detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)malloc(need);
        if (!detail) continue;
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA dev;
        memset(&dev, 0, sizeof(dev));
        dev.cbSize = sizeof(dev);
        if (SetupDiGetDeviceInterfaceDetailW(info, &ifc, detail, need, NULL, &dev)) {
            HANDLE h = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   NULL, OPEN_EXISTING, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                STORAGE_DEVICE_NUMBER num;
                DWORD n = 0;
                if (DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &num, sizeof(num), &n, NULL) &&
                    (int)num.DeviceNumber == g_disk.index) {
                    DEVINST parent = 0;
                    if (CM_Get_Parent(&parent, dev.DevInst, 0) == CR_SUCCESS)
                        g_disk.pciDev = parent;
                    CloseHandle(h);
                    free(detail);
                    break;
                }
                CloseHandle(h);
            }
        }
        free(detail);
    }
    SetupDiDestroyDeviceInfoList(info);
}

static OptF SampleDiskTemp() {
    if (!g_disk.nvme) return OptNone();
    constexpr size_t header = offsetof(STORAGE_PROTOCOL_DATA_DESCRIPTOR, ProtocolSpecificData);
    alignas(STORAGE_PROTOCOL_DATA_DESCRIPTOR) BYTE buf[sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) + 512]{};
    STORAGE_PROPERTY_QUERY* query = (STORAGE_PROPERTY_QUERY*)buf;
    query->PropertyId = StorageDeviceProtocolSpecificProperty;
    query->QueryType = PropertyStandardQuery;
    STORAGE_PROTOCOL_SPECIFIC_DATA* proto = (STORAGE_PROTOCOL_SPECIFIC_DATA*)query->AdditionalParameters;
    proto->ProtocolType = ProtocolTypeNvme;
    proto->DataType = NVMeDataTypeLogPage;
    proto->ProtocolDataRequestValue = 2;
    proto->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    proto->ProtocolDataLength = 512;
    DWORD ret = 0;
    if (!DiskIoctl(IOCTL_STORAGE_QUERY_PROPERTY, buf, sizeof(buf), buf, sizeof(buf), &ret))
        return OptNone();
    if (ret < sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) + 3) return OptNone();
    STORAGE_PROTOCOL_DATA_DESCRIPTOR* out = (STORAGE_PROTOCOL_DATA_DESCRIPTOR*)buf;
    DWORD off = out->ProtocolSpecificData.ProtocolDataOffset;
    if (off < sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) || off > ret - header - 3) return OptNone();
    const BYTE* log = buf + header + off;
    int kelvin = log[1] | (log[2] << 8);
    if (kelvin < 200 || kelvin > 400) return OptNone();
    return OptVal((float)(kelvin - 273));
}

static OptF SampleDiskUtil() {
    DISK_PERFORMANCE perf;
    memset(&perf, 0, sizeof(perf));
    DWORD ret = 0;
    if (!DiskIoctl(IOCTL_DISK_PERFORMANCE, NULL, 0, &perf, sizeof(perf), &ret) || ret < sizeof(perf)) {
        g_disk.havePerf = false;
        return OptNone();
    }
    LONGLONG idle = perf.IdleTime.QuadPart;
    LONGLONG query = perf.QueryTime.QuadPart;
    OptF out = OptNone();
    if (g_disk.havePerf) {
        LONGLONG idleDelta = idle - g_disk.lastIdle;
        LONGLONG queryDelta = query - g_disk.lastQuery;
        if (queryDelta > 0 && idleDelta >= 0) {
            double busy = 1.0 - (double)idleDelta / (double)queryDelta;
            if (busy < 0) busy = 0;
            if (busy > 1) busy = 1;
            out = OptVal((float)(busy * 100.0));
        }
    }
    g_disk.lastIdle = idle;
    g_disk.lastQuery = query;
    g_disk.havePerf = true;
    return out;
}

static float PcieLaneGBs(ULONG gen) {
    if (gen == 1) return 0.250f;
    if (gen == 2) return 0.500f;
    if (gen == 3) return 0.985f;
    if (gen == 4) return 1.969f;
    if (gen == 5) return 3.938f;
    if (gen == 6) return 7.563f;
    return 0;
}

OptF DiskLinkBandwidth() {
    if (!g_disk.handle) return OptNone();
    FindDiskController();
    if (!g_disk.pciDev) return OptNone();
    ULONG speed = 0, width = 0;
    DEVPROPTYPE type = 0;
    ULONG size = sizeof(speed);
    if (CM_Get_DevNode_PropertyW(g_disk.pciDev, &kPciCurrentLinkSpeed,
                                 &type, (PBYTE)&speed, &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_UINT32)
        return OptNone();
    size = sizeof(width);
    if (CM_Get_DevNode_PropertyW(g_disk.pciDev, &kPciCurrentLinkWidth,
                                 &type, (PBYTE)&width, &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_UINT32)
        return OptNone();
    float lane = PcieLaneGBs(speed);
    if (lane <= 0 || width == 0 || width > 16) return OptNone();
    return OptVal(lane * (float)width);
}

// Cache the drive-letter topology, not the amount of free space.
static DWORD DiscoverDrives() {
    DWORD drives = GetLogicalDrives();
    DWORD result = 0;
    wchar_t root[] = L"A:\\";
    for (unsigned i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        root[0] = static_cast<wchar_t>(L'A' + i);
        if (GetDriveTypeW(root) == DRIVE_FIXED && VolumeDisk(root[0]) == g_disk.index)
            result |= 1u << i;
    }
    return result;
}

static bool SampleDiskFree(unsigned long long* bytes) {
    DWORD now = GetTickCount();
    if (!g_disk.lastDiscovery || now - g_disk.lastDiscovery >= 30000) {
        g_disk.drives = DiscoverDrives();
        g_disk.lastDiscovery = now;
    }
    if (!g_disk.drives) return false;
    unsigned long long sum = 0;
    wchar_t root[] = L"A:\\";
    for (unsigned i = 0; i < 26; ++i) {
        if (!(g_disk.drives & (1u << i))) continue;
        root[0] = static_cast<wchar_t>(L'A' + i);
        ULARGE_INTEGER avail;
        if (!GetDiskFreeSpaceExW(root, &avail, NULL, NULL)) {
            g_disk.lastDiscovery = 0;
            return false;
        }
        sum += avail.QuadPart;
    }
    *bytes = sum;
    return true;
}

static void SampleDisk(Snapshot* s) {
    if (!OpenDisk()) return;
    if (!g_disk.identified) LoadDiskIdentity();
    wcsncpy_s(s->diskName, g_disk.name, _TRUNCATE);
    s->diskTotalOk = g_disk.totalOk;
    s->diskTotalBytes = g_disk.totalBytes;
    s->diskUtil = SampleDiskUtil();
    s->diskTemp = SampleDiskTemp();
    s->diskFreeOk = SampleDiskFree(&s->diskFreeBytes);
}

struct NetState {
    ULONG ifIndex;
    bool have;
    ULONGLONG lastIn;
    ULONGLONG lastOut;
    DWORD lastTick;
    DWORD lastDiscovery;
};

static NetState g_net;

static ULONG PickNetIndex() {
    ULONG size = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS, NULL, NULL, &size);
    if (!size) return 0;
    IP_ADAPTER_ADDRESSES* buf = (IP_ADAPTER_ADDRESSES*)malloc(size);
    if (!buf) return 0;
    ULONG chosen = 0;
    ULONG fallback = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS, NULL, buf, &size) == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES* a = buf; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (a->IfType == IF_TYPE_TUNNEL) continue;
            if (!fallback) fallback = a->IfIndex;
            if (a->FirstGatewayAddress) { chosen = a->IfIndex; break; }
        }
    }
    free(buf);
    return chosen ? chosen : fallback;
}

static void SampleNet(Snapshot* s) {
    DWORD now = GetTickCount();
    if (!g_net.lastDiscovery || now - g_net.lastDiscovery >= (g_net.ifIndex ? 15000u : 2000u)) {
        ULONG idx = PickNetIndex();
        if (g_net.ifIndex != idx) g_net.have = false;
        g_net.ifIndex = idx;
        g_net.lastDiscovery = now;
    }
    if (!g_net.ifIndex) return;
    MIB_IF_ROW2 row{};
    row.InterfaceIndex = g_net.ifIndex;
    if (GetIfEntry2(&row) != NO_ERROR || row.OperStatus != IfOperStatusUp) {
        g_net = {};
        return;
    }
    if (row.Alias[0]) wcsncpy_s(s->netName, row.Alias, _TRUNCATE);
    else if (row.Description[0]) wcsncpy_s(s->netName, row.Description, _TRUNCATE);
    ULONGLONG link = row.ReceiveLinkSpeed;
    if (row.TransmitLinkSpeed > link) link = row.TransmitLinkSpeed;
    if (link == UINT64_MAX) link = 0;
    if (link > 0) s->netLinkGbps = OptVal((float)(link / 1000000000.0));

    const DWORD elapsed = now - g_net.lastTick;
    if (g_net.have && elapsed && row.InOctets >= g_net.lastIn && row.OutOctets >= g_net.lastOut) {
        double bytes = double(row.InOctets - g_net.lastIn) + double(row.OutOctets - g_net.lastOut);
        double bytesPerSec = bytes * 1000.0 / elapsed;
        s->netRateMBs = OptVal(float(bytesPerSec / 1000000.0));
        if (link) {
            double util = bytesPerSec * 800.0 / double(link);
            s->netUtil = OptVal(float(util > 100 ? 100 : util));
        }
    }
    g_net.lastIn = row.InOctets;
    g_net.lastOut = row.OutOctets;
    g_net.lastTick = now;
    g_net.have = true;
}

void SampleCounters(Snapshot& s) {
    SampleDisk(&s);
    SampleNet(&s);
}

void ResetCounters() {
    CloseDisk();
    g_disk = {};
    g_net = {};
}
