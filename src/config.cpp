#include "config.h"
#include "layout.h"
#include <shlobj.h>
#include <limits.h>

static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t kRunValue[] = L"sys-monitor";

static bool CanStoreSettings(const wchar_t* dir, const wchar_t* path) {
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) return false;
        CloseHandle(file);
        return true;
    }
    wchar_t probe[MAX_PATH];
    if (_snwprintf_s(probe, _TRUNCATE, L"%s\\sys-monitor-%lu.tmp", dir, GetCurrentProcessId()) < 0)
        return false;
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static void ConfigResolveIniPath(Config* c) {
    wchar_t dir[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t* slash = n && n < MAX_PATH ? wcsrchr(dir, L'\\') : nullptr;
    if (slash) {
        *slash = 0;
        if (_snwprintf_s(c->iniPath, _TRUNCATE, L"%s\\sys-monitor.ini", dir) >= 0 &&
            CanStoreSettings(dir, c->iniPath)) return;
    }
    wchar_t appdata[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        wchar_t folder[MAX_PATH];
        if (_snwprintf_s(folder, _TRUNCATE, L"%s\\sys-monitor", appdata) >= 0 &&
            _snwprintf_s(c->iniPath, _TRUNCATE, L"%s\\sys-monitor.ini", folder) >= 0) {
            CreateDirectoryW(folder, NULL);
            return;
        }
    }
    c->iniPath[0] = 0;
}

void ConfigDefaultRect(RECT* out, UINT dpi) {
    int w = DpiScale(600, dpi);
    int h = FixedClientHeight(dpi, false);
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int margin = DpiScale(12, dpi);
    out->right = work.right - margin;
    out->left = out->right - w;
    out->top = work.top + margin;
    out->bottom = out->top + h;
}

void ConfigClampRect(RECT* r) {
    int w = r->right - r->left;
    int h = r->bottom - r->top;
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromRect(r, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi)) {
        ConfigDefaultRect(r, GetDpiForSystem());
        return;
    }
    RECT work = mi.rcWork;
    w = ClampInt(w, 1, work.right - work.left);
    h = ClampInt(h, 1, work.bottom - work.top);
    r->left = ClampInt(r->left, work.left, work.right - w);
    r->top = ClampInt(r->top, work.top, work.bottom - h);
    r->right = r->left + w;
    r->bottom = r->top + h;
}

static int IniInt(const wchar_t* path, const wchar_t* sec, const wchar_t* key, int def) {
    return GetPrivateProfileIntW(sec, key, def, path);
}

void ConfigLoad(Config* c) {
    *c = {};
    c->topmost = true;
    c->snap = true;
    c->pollHz = 1.0f;
    ConfigResolveIniPath(c);
    if (!*c->iniPath || GetFileAttributesW(c->iniPath) == INVALID_FILE_ATTRIBUTES) return;

    int x = IniInt(c->iniPath, L"window", L"x", INT_MIN);
    int y = IniInt(c->iniPath, L"window", L"y", INT_MIN);
    int w = IniInt(c->iniPath, L"window", L"w", 0);
    int h = IniInt(c->iniPath, L"window", L"h", 0);
    if (x != INT_MIN && y != INT_MIN && w > 0 && h > 0 && x <= INT_MAX - w && y <= INT_MAX - h) {
        c->hasPos = true;
        c->x = x;
        c->y = y;
        c->w = w;
        c->h = h;
    }
    c->topmost = IniInt(c->iniPath, L"window", L"topmost", 1) != 0;
    c->snap = IniInt(c->iniPath, L"window", L"snap", 1) != 0;

    wchar_t buf[128];
    GetPrivateProfileStringW(L"general", L"poll_hz", L"1", buf, 128, c->iniPath);
    wchar_t* end;
    float hz = wcstof(buf, &end);
    if (end == buf || !_finite(hz)) return;
    if (hz < 0.5f) hz = 0.5f;
    if (hz > 2.0f) hz = 2.0f;
    c->pollHz = hz;
}

static void IniWrite(const wchar_t* path, const wchar_t* sec, const wchar_t* key, const wchar_t* val) {
    WritePrivateProfileStringW(sec, key, val, path);
}

void ConfigSave(const Config* c) {
    if (!*c->iniPath) return;
    wchar_t buf[64];
    swprintf_s(buf, L"%d", c->x); IniWrite(c->iniPath, L"window", L"x", buf);
    swprintf_s(buf, L"%d", c->y); IniWrite(c->iniPath, L"window", L"y", buf);
    swprintf_s(buf, L"%d", c->w); IniWrite(c->iniPath, L"window", L"w", buf);
    swprintf_s(buf, L"%d", c->h); IniWrite(c->iniPath, L"window", L"h", buf);
    IniWrite(c->iniPath, L"window", L"topmost", c->topmost ? L"1" : L"0");
    IniWrite(c->iniPath, L"window", L"snap", c->snap ? L"1" : L"0");
    IniWrite(c->iniPath, L"window", L"clickthrough", nullptr);
    swprintf_s(buf, L"%.2f", c->pollHz); IniWrite(c->iniPath, L"general", L"poll_hz", buf);
}

bool AutostartIsEnabled() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    wchar_t val[MAX_PATH * 2];
    DWORD type = 0, size = sizeof(val);
    LONG rc = RegQueryValueExW(key, kRunValue, NULL, &type, (LPBYTE)val, &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ);
}

bool AutostartSet(bool enable) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS)
        return false;
    LONG rc;
    if (enable) {
        wchar_t path[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (!n || n >= MAX_PATH) {
            RegCloseKey(key);
            return false;
        }
        wchar_t quoted[MAX_PATH + 4];
        swprintf_s(quoted, L"\"%s\"", path);
        rc = RegSetValueExW(key, kRunValue, 0, REG_SZ, (const BYTE*)quoted,
                            (DWORD)((wcslen(quoted) + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}
