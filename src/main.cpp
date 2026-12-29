#include "common.h"
#include "config.h"
#include "sensors.h"
#include "layout.h"
#include "trayicon.h"
#include "render.h"
#include "snap.h"
#include <dbt.h>

int RunSelfTest();

struct App {
    HWND hwnd;
    Config cfg;
    LayoutText text;
    History hist;
    RenderState render;
    HICON trayIcon;
    UINT dpi;
    UINT taskbarCreated;
    bool trayAdded;
    DWORD trayPx[kTrayMaxSize * kTrayMaxSize];
    int traySize;
    wchar_t lastTip[128];
    int minW;
    SnapTargets snapTargets;
};

static App g;

static void ApplyLayered(HWND hwnd) {
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED | WS_EX_TOOLWINDOW;
    ex &= ~WS_EX_APPWINDOW;
    ex &= ~WS_EX_TRANSPARENT;
    if (g.cfg.topmost) ex |= WS_EX_TOPMOST;
    else ex &= ~WS_EX_TOPMOST;
    SetWindowLongW(hwnd, GWL_EXSTYLE, ex);
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
}

static void ApplyTopmost(HWND hwnd) {
    SetWindowPos(hwnd, g.cfg.topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void SaveSoon() {
    SetTimer(g.hwnd, kTimerSave, 400, NULL);
}

static void CaptureRect() {
    RECT r;
    GetWindowRect(g.hwnd, &r);
    g.cfg.hasPos = true;
    g.cfg.x = r.left;
    g.cfg.y = r.top;
    g.cfg.w = r.right - r.left;
    g.cfg.h = r.bottom - r.top;
}

static void RefreshTray(bool force) {
    if (!g.hwnd) return;
    static DWORD px[kTrayMaxSize * kTrayMaxSize];
    int size = TrayIconSize();
    size_t bytes = (size_t)size * size * sizeof(DWORD);
    TrayDrawPixels(size, &g.hist, px);
    bool iconChanged = force || size != g.traySize || memcmp(px, g.trayPx, bytes) != 0;
    bool tipChanged = force || wcscmp(g.lastTip, g.text.tooltip) != 0;
    if (g.trayAdded && !iconChanged && !tipChanged) return;
    if (iconChanged) {
        HICON icon = TrayMakeIcon(size, px);
        if (!icon) return;
        if (g.trayIcon) DestroyIcon(g.trayIcon);
        g.trayIcon = icon;
        memcpy(g.trayPx, px, bytes);
        g.traySize = size;
    }
    if (g.trayAdded)
        g.trayAdded = TrayUpdate(g.hwnd, iconChanged ? g.trayIcon : nullptr, g.text.tooltip);
    if (!g.trayAdded)
        g.trayAdded = TrayAdd(g.hwnd, g.trayIcon, g.text.tooltip);
    wcsncpy_s(g.lastTip, g.text.tooltip, _TRUNCATE);
}

static int ClientHeight() {
    return FixedClientHeight(g.dpi, g.text.headerFps[0] != 0);
}

static void UpdateMinimumWidth() {
    HDC hdc = GetDC(g.hwnd);
    if (!hdc) return;
    int minimum = MinClientWidth(hdc, g.render, g.text);
    if (minimum > g.minW) g.minW = minimum;
    ReleaseDC(g.hwnd, hdc);
    RECT r;
    if (!GetWindowRect(g.hwnd, &r)) return;
    int w = r.right - r.left;
    int h = ClientHeight();
    if (w < g.minW) w = g.minW;
    if (w == r.right - r.left && h == r.bottom - r.top) return;
    r.right = r.left + w;
    ConfigClampRect(&r);
    SetWindowPos(g.hwnd, nullptr, r.left, r.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Only the sampling timer advances history. Resizing, showing and repainting
// reuse the latest immutable display data, including while hidden in the tray.
static void SampleAndUpdate() {
    Snapshot sample{};
    SensorsSample(&sample);
    FormatSnapshot(sample, g.text);
    g.hist.push(g.text);
    if (IsWindowVisible(g.hwnd)) {
        UpdateMinimumWidth();
        InvalidateRect(g.hwnd, nullptr, FALSE);
    }
    RefreshTray(false);
}

static void ShowHud(bool show) {
    if (show) UpdateMinimumWidth();
    ShowWindow(g.hwnd, show ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (show) InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void ResetPosition() {
    RECT r;
    ConfigDefaultRect(&r, g.dpi);
    SetWindowPos(g.hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    CaptureRect();
    SaveSoon();
}

static void ToggleTopmost() {
    g.cfg.topmost = !g.cfg.topmost;
    g.render.topmost = g.cfg.topmost;
    ApplyTopmost(g.hwnd);
    SaveSoon();
    InvalidateRect(g.hwnd, NULL, FALSE);
}

static void ToggleSnap() {
    g.cfg.snap = !g.cfg.snap;
    g.render.snap = g.cfg.snap;
    if (!g.cfg.snap) g.render.snapGuide = 0;
    SaveSoon();
    InvalidateRect(g.hwnd, NULL, FALSE);
}

static void HideNameTip() {
    if (!g.render.hoverTip[0]) return;
    g.render.hoverTip[0] = 0;
    InvalidateRect(g.hwnd, NULL, FALSE);
}

static void NoteNameHover(HWND hwnd, int x, int y) {
    RECT cr;
    GetClientRect(hwnd, &cr);
    HDC hdc = GetDC(hwnd);
    const wchar_t* name = hdc ? ClippedNameAt(hdc, g.render, cr, g.text, x, y) : nullptr;
    if (hdc) ReleaseDC(hwnd, hdc);
    bool moved = g.render.hoverX != x || g.render.hoverY != y;
    bool changed = (!name && g.render.hoverTip[0]) || (name && wcscmp(g.render.hoverTip, name) != 0);
    g.render.hoverX = x;
    g.render.hoverY = y;
    if (name) wcsncpy_s(g.render.hoverTip, name, _TRUNCATE);
    else g.render.hoverTip[0] = 0;
    if (changed || (name && moved)) InvalidateRect(hwnd, NULL, FALSE);
}

static void ApplySnap(RECT& bounds, UINT edge) {
    if (!g.cfg.snap) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    HMONITOR monitor = MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST);
    const RECT* work = GetMonitorInfoW(monitor, &mi) ? &mi.rcWork : nullptr;
    int guides = g.snapTargets.Adjust(bounds, edge, g.minW, g.dpi, work);
    if (guides != g.render.snapGuide) {
        g.render.snapGuide = guides;
        InvalidateRect(g.hwnd, NULL, FALSE);
    }
}

static LRESULT HitTest(HWND hwnd, int x, int y) {
    RECT wr;
    GetWindowRect(hwnd, &wr);
    int border = DpiScale(6, g.dpi);
    bool left = x < wr.left + border;
    bool right = x >= wr.right - border;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    POINT pt{x, y};
    ScreenToClient(hwnd, &pt);
    RECT cr;
    GetClientRect(hwnd, &cr);
    if (HitButton(cr.right, cr.bottom, g.dpi, pt.x, pt.y) != BTN_NONE)
        return HTCLIENT;
    return HTCAPTION;
}

static void Paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    if (hdc && g.render.dpi) RenderPaint(g.render, hdc, cr, g.text, g.hist);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g.taskbarCreated && g.taskbarCreated) {
        g.trayAdded = false;
        RefreshTray(true);
        return 0;
    }
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wParam) {
            if (IsZoomed(hwnd)) {
                NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)lParam;
                MONITORINFO mi;
                memset(&mi, 0, sizeof(mi));
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
                    p->rgrc[0] = mi.rcWork;
            }
            return 0;
        }
        break;
    case WM_NCACTIVATE:
        return TRUE;
    case WM_NCPAINT:
        return 0;
    case WM_NCHITTEST:
        return HitTest(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lParam;
        mm->ptMinTrackSize.x = g.minW > 0 ? g.minW : DpiScale(150, g.dpi);
        mm->ptMinTrackSize.y = ClientHeight();
        mm->ptMaxTrackSize.y = ClientHeight();
        return 0;
    }
    case WM_DPICHANGED: {
        if (!g.render.dpi) break;
        g.dpi = HIWORD(wParam);
        RenderSetDpi(&g.render, g.dpi);
        g.minW = 0;
        RECT* rec = (RECT*)lParam;
        SetWindowPos(hwnd, NULL, rec->left, rec->top, rec->right - rec->left, ClientHeight(),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateMinimumWidth();
        RefreshTray(true);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_DISPLAYCHANGE: {
        SensorsDevicesChanged();
        RECT r;
        GetWindowRect(hwnd, &r);
        ConfigClampRect(&r);
        SetWindowPos(hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DEVICECHANGE:
        if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE)
            SensorsDevicesChanged();
        return TRUE;
    case WM_SETTINGCHANGE:
        RefreshTray(true);
        break;
    case WM_ENTERSIZEMOVE:
        HideNameTip();
        if (g.cfg.snap) g.snapTargets.Capture();
        return 0;
    case WM_MOVING:
        ApplySnap(*reinterpret_cast<RECT*>(lParam), 0);
        return TRUE;
    case WM_SIZING: {
        RECT* r = reinterpret_cast<RECT*>(lParam);
        r->bottom = r->top + ClientHeight();
        ApplySnap(*r, static_cast<UINT>(wParam));
        if (r->right - r->left < g.minW) {
            if (wParam == WMSZ_LEFT) r->left = r->right - g.minW;
            else r->right = r->left + g.minW;
        }
        return TRUE;
    }
    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS* wp = (WINDOWPOS*)lParam;
        if (!(wp->flags & SWP_NOSIZE)) {
            wp->cy = ClientHeight();
            if (wp->cx < g.minW) wp->cx = g.minW;
        }
        break;
    }
    case WM_EXITSIZEMOVE:
        g.render.snapGuide = 0;
        CaptureRect();
        SaveSoon();
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_TIMER:
        if (wParam == kTimerSample) SampleAndUpdate();
        else if (wParam == kTimerSave) {
            KillTimer(hwnd, kTimerSave);
            CaptureRect();
            ConfigSave(&g.cfg);
        } else if (wParam == kTimerHover) {
            KillTimer(hwnd, kTimerHover);
            g.render.btnAlpha = g.render.hoverWindow ? 0.85f : 0.55f;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme;
        memset(&tme, 0, sizeof(tme));
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        if (!g.render.hoverWindow) {
            g.render.hoverWindow = true;
            SetTimer(hwnd, kTimerHover, 120, NULL);
        }
        RECT cr; GetClientRect(hwnd, &cr);
        HudButton b = HitButton(cr.right, cr.bottom, g.dpi, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (b != g.render.hoverBtn) {
            g.render.hoverBtn = b;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        NoteNameHover(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return 0;
    }
    case WM_NCMOUSEMOVE: {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &pt);
        NoteNameHover(hwnd, pt.x, pt.y);
        break;
    }
    case WM_MOUSELEAVE:
        g.render.hoverWindow = false;
        g.render.hoverBtn = BTN_NONE;
        HideNameTip();
        SetTimer(hwnd, kTimerHover, 120, NULL);
        return 0;
    case WM_NCMOUSELEAVE:
        HideNameTip();
        break;
    case WM_NCLBUTTONDOWN:
    case WM_LBUTTONDOWN:
        HideNameTip();
        break;
    case WM_LBUTTONUP: {
        RECT cr; GetClientRect(hwnd, &cr);
        HudButton b = HitButton(cr.right, cr.bottom, g.dpi, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (b == BTN_PIN) ToggleTopmost();
        else if (b == BTN_SNAP) ToggleSnap();
        else if (b == BTN_HIDE) ShowHud(false);
        else if (b == BTN_CLOSE) DestroyWindow(hwnd);
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_MINIMIZE) {
            ShowHud(false);
            return 0;
        }
        break;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case kTrayMsg:
        if (lParam == WM_LBUTTONUP) ShowHud(!IsWindowVisible(hwnd));
        else if (lParam == WM_RBUTTONUP)
            TrayShowMenu(hwnd, IsWindowVisible(hwnd) != FALSE, g.cfg.topmost, AutostartIsEnabled());
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDM_SHOWHIDE: ShowHud(!IsWindowVisible(hwnd)); break;
        case IDM_TOPMOST: ToggleTopmost(); break;
        case IDM_AUTOSTART: AutostartSet(!AutostartIsEnabled()); break;
        case IDM_RESETPOS: ResetPosition(); break;
        case IDM_QUIT: DestroyWindow(hwnd); break;
        }
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, kTimerSample);
        CaptureRect();
        ConfigSave(&g.cfg);
        if (g.trayAdded) TrayRemove(hwnd);
        if (g.trayIcon) DestroyIcon(g.trayIcon);
        RenderShutdown(&g.render);
        SensorsShutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static int DumpSensors(const wchar_t* path) {
    SensorsInit();
    Snapshot s;
    SensorsSample(&s);
    Sleep(250);
    SensorsSample(&s);
    bool written = SensorsDump(path, &s);
    SensorsShutdown();
    return written ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2 && !_wcsicmp(argv[1], L"--self-test")) {
        int rc = RunSelfTest();
        LocalFree(argv);
        return rc;
    }
    if (argv && argc >= 2 && !_wcsicmp(argv[1], L"--dump-sensors")) {
        const wchar_t* path = (argc >= 3) ? argv[2] : L"sys-monitor-sensors.txt";
        int rc = DumpSensors(path);
        LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);

    HANDLE mutex = CreateMutexW(NULL, FALSE, kMutexName);
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kWndClass, L"sys-monitor");
        if (existing) {
            ShowWindow(existing, SW_SHOWNOACTIVATE);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        return 0;
    }

    ConfigLoad(&g.cfg);
    g.dpi = GetDpiForSystem();

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.lpszClassName = kWndClass;
    if (!RegisterClassExW(&wc)) {
        CloseHandle(mutex);
        return 1;
    }

    RECT r;
    if (g.cfg.hasPos) {
        r.left = g.cfg.x; r.top = g.cfg.y;
        r.right = r.left + g.cfg.w; r.bottom = r.top + g.cfg.h;
        ConfigClampRect(&r);
    } else {
        ConfigDefaultRect(&r, g.dpi);
    }

    DWORD style = WS_OVERLAPPEDWINDOW;
    DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | (g.cfg.topmost ? WS_EX_TOPMOST : 0);
    g.hwnd = CreateWindowExW(ex, kWndClass, L"sys-monitor", style,
                             r.left, r.top, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, inst, NULL);
    if (!g.hwnd) {
        CloseHandle(mutex);
        return 1;
    }
    SetWindowPos(g.hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    g.dpi = GetDpiForWindow(g.hwnd);
    if (!g.cfg.hasPos) {
        ConfigDefaultRect(&r, g.dpi);
        SetWindowPos(g.hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        GetWindowRect(g.hwnd, &r);
        SetWindowPos(g.hwnd, NULL, r.left, r.top, r.right - r.left, ClientHeight(),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    RenderInit(&g.render, g.dpi);
    g.render.topmost = g.cfg.topmost;
    g.render.snap = g.cfg.snap;
    ApplyLayered(g.hwnd);
    ApplyTopmost(g.hwnd);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    // Rounded corners make Windows fade the window underneath when this HUD is in front.
    int corner = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(g.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    COLORREF border = kBorder;
    DwmSetWindowAttribute(g.hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));

    g.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SensorsInit();
    SampleAndUpdate();
    ShowHud(true);
    const UINT interval = static_cast<UINT>(1000.0f / g.cfg.pollHz + 0.5f);
    if (!SetTimer(g.hwnd, kTimerSample, interval, NULL)) {
        DestroyWindow(g.hwnd);
        CloseHandle(mutex);
        return 1;
    }

    MSG msg{};
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CloseHandle(mutex);
    return result == -1 ? 1 : (int)msg.wParam;
}
