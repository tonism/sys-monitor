#pragma once
#include "common.h"
#include "layout.h"

enum HudButton {
    BTN_NONE = 0,
    BTN_PIN,
    BTN_SNAP,
    BTN_HIDE,
    BTN_CLOSE
};

struct RenderState {
    HFONT fontBig;
    HFONT fontName;
    HFONT fontSpec;
    HFONT fontThin;
    HFONT fontFps;
    TEXTMETRICW bigMetrics, unitMetrics, specMetrics;
    int bigInkHeight, specInkHeight;
    HDC buffer;
    HBITMAP bitmap;
    SIZE size;
    UINT dpi;
    bool hoverWindow;
    HudButton hoverBtn;
    bool topmost;
    bool snap;
    int snapGuide;
    float btnAlpha;
};

void RenderInit(RenderState* rs, UINT dpi);
void RenderShutdown(RenderState* rs);
void RenderSetDpi(RenderState* rs, UINT dpi);
RECT ButtonClusterRect(int clientW, int clientH, UINT dpi);
HudButton HitButton(int clientW, int clientH, UINT dpi, int x, int y);
COLORREF HeatColor(int pct, bool ok);
int MinClientWidth(HDC dc, const RenderState& rs, const LayoutText& text);
void RenderPaint(RenderState& rs, HDC dest, const RECT& client, const LayoutText& text,
                 const History& hist);
