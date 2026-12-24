#include "trayicon.h"
#include "render.h"

int TrayIconSize() {
    return ClampInt(GetSystemMetrics(SM_CXSMICON), 16, kTrayMaxSize);
}

static DWORD OpaquePx(COLORREF c) {
    return 0xFF000000 | (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
}

// Four level bars (GPU, VRAM, CPU, RAM) from the newest sample, in the HUD's heat colours.
// A missing reading leaves only the track. Gaps are transparent.
void TrayDrawPixels(int size, const History* h, DWORD* px) {
    memset(px, 0, (size_t)size * size * sizeof(DWORD));
    constexpr Metric bars[] = {kGpu, kVram, kCpu, kRam};
    int gap = size / 12 > 1 ? size / 12 : 1;
    int barW = (size - 3 * gap) / 4;
    int left = (size - 4 * barW - 3 * gap) / 2;
    int top = size / 24;
    int barH = size - 2 * top;
    for (int i = 0; i < 4; i++) {
        float v = h->at(bars[i], 0);
        int level = 0;
        DWORD lit = 0;
        if (v >= 0) {
            level = ClampInt((int)(v / 100.0f * barH + 0.5f), gap, barH);
            lit = OpaquePx(HeatColor(RoundPct(v), true));
        }
        int x0 = left + i * (barW + gap);
        for (int y = 0; y < barH; y++) {
            DWORD argb = y >= barH - level ? lit : OpaquePx(kTrayTrack);
            for (int x = x0; x < x0 + barW; x++) px[(top + y) * size + x] = argb;
        }
    }
}

HICON TrayMakeIcon(int size, const DWORD* px) {
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP color = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!color) return NULL;
    if (!bits) { DeleteObject(color); return NULL; }
    memcpy(bits, px, (size_t)size * size * sizeof(DWORD));

    static const BYTE maskBits[kTrayMaxSize * kTrayMaxSize / 8] = {0};
    HBITMAP mask = CreateBitmap(size, size, 1, 1, maskBits);
    if (!mask) { DeleteObject(color); return NULL; }
    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

static void FillNid(NOTIFYICONDATAW* nid, HWND hwnd, HICON icon, const wchar_t* tip) {
    memset(nid, 0, sizeof(*nid));
    nid->cbSize = sizeof(*nid);
    nid->hWnd = hwnd;
    nid->uID = 1;
    nid->uFlags = NIF_MESSAGE | NIF_TIP;
    if (icon) nid->uFlags |= NIF_ICON;
    nid->uCallbackMessage = kTrayMsg;
    nid->hIcon = icon;
    if (tip) wcsncpy_s(nid->szTip, tip, _TRUNCATE);
}

bool TrayAdd(HWND hwnd, HICON icon, const wchar_t* tip) {
    NOTIFYICONDATAW nid;
    FillNid(&nid, hwnd, icon, tip);
    return Shell_NotifyIconW(NIM_ADD, &nid) == TRUE;
}

void TrayRemove(HWND hwnd) {
    NOTIFYICONDATAW nid;
    FillNid(&nid, hwnd, NULL, NULL);
    nid.uFlags = 0;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

bool TrayUpdate(HWND hwnd, HICON icon, const wchar_t* tip) {
    NOTIFYICONDATAW nid;
    FillNid(&nid, hwnd, icon, tip);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) == TRUE;
}

void TrayShowMenu(HWND hwnd, bool visible, bool topmost, bool clickthrough, bool autostart) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_SHOWHIDE, visible ? L"Hide" : L"Show");
    AppendMenuW(menu, MF_STRING | (topmost ? MF_CHECKED : 0), IDM_TOPMOST, L"Always on top");
    AppendMenuW(menu, MF_STRING | (clickthrough ? MF_CHECKED : 0), IDM_CLICKTHROUGH, L"Click-through");
    AppendMenuW(menu, MF_STRING | (autostart ? MF_CHECKED : 0), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(menu, MF_STRING, IDM_RESETPOS, L"Reset position");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_QUIT, L"Quit");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
}
