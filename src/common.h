#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <float.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

static const wchar_t kWndClass[] = L"SysMonitorHud";
static const wchar_t kMutexName[] = L"Local\\sys-monitor.single";
static const UINT kTrayMsg = WM_APP + 1;
static const UINT kTimerSample = 1;
static const UINT kTimerSave = 2;
static const UINT kTimerHover = 3;

enum {
    IDM_SHOWHIDE = 1001,
    IDM_TOPMOST,
    IDM_AUTOSTART,
    IDM_RESETPOS,
    IDM_QUIT
};

struct OptF {
    bool ok;
    float v;
};

constexpr OptF OptNone() { return {}; }
constexpr OptF OptVal(float v) { return {true, v}; }

inline int DpiScale(int logical, UINT dpi) {
    return MulDiv(logical, (int)dpi, 96);
}

inline int ClampInt(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static const COLORREF kBg = RGB(0, 0, 0);
static const COLORREF kText = RGB(255, 255, 255);
static const COLORREF kMuted = RGB(126, 132, 142);
static const COLORREF kLabel = RGB(140, 140, 140);
static const COLORREF kBorder = RGB(51, 51, 51);
static const COLORREF kTrayTrack = RGB(58, 58, 58);
static const COLORREF kBar = RGB(52, 52, 52);
static const COLORREF kTrack = RGB(14, 14, 14);
static const COLORREF kEdge = RGB(245, 245, 245);
static const COLORREF kSpecDim = RGB(108, 108, 108);
