#include "render.h"
#include "snap.h"
#include <initializer_list>

static HFONT MakeFont(UINT dpi, int dip, int weight) {
    int px = -DpiScale(dip, dpi);
    return CreateFontW(px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

// Use the same digit height for each chip. Measuring every glyph during paint
// both costs time and shifts the spec baselines as the numbers change.
static int DigitHeight(HDC dc, HFONT font, TEXTMETRICW& metrics) {
    HGDIOBJ old = SelectObject(dc, font);
    GetTextMetricsW(dc, &metrics);
    MAT2 identity{};
    identity.eM11.value = identity.eM22.value = 1;
    GLYPHMETRICS glyph{};
    DWORD result = GetGlyphOutlineW(dc, L'0', GGO_METRICS, &glyph, 0, nullptr, &identity);
    SelectObject(dc, old);
    return result == GDI_ERROR ? metrics.tmAscent - metrics.tmInternalLeading : glyph.gmptGlyphOrigin.y;
}

void RenderInit(RenderState* rs, UINT dpi) {
    *rs = {};
    rs->btnAlpha = 0.55f;
    RenderSetDpi(rs, dpi);
}

static void FreeBuffer(RenderState& rs) {
    if (rs.buffer) DeleteDC(rs.buffer);
    if (rs.bitmap) DeleteObject(rs.bitmap);
    rs.buffer = nullptr;
    rs.bitmap = nullptr;
    rs.size = {};
}

void RenderShutdown(RenderState* rs) {
    FreeBuffer(*rs);
    for (HFONT font : {rs->fontBig, rs->fontName, rs->fontSpec, rs->fontThin, rs->fontFps})
        if (font) DeleteObject(font);
    rs->fontBig = rs->fontName = rs->fontSpec = rs->fontThin = rs->fontFps = nullptr;
}

void RenderSetDpi(RenderState* rs, UINT dpi) {
    RenderShutdown(rs);
    rs->dpi = dpi;
    rs->fontBig = MakeFont(dpi, 40, FW_LIGHT);
    rs->fontName = MakeFont(dpi, 12, FW_NORMAL);
    rs->fontSpec = MakeFont(dpi, 11, FW_NORMAL);
    rs->fontThin = MakeFont(dpi, 12, FW_LIGHT);
    rs->fontFps = MakeFont(dpi, 16, FW_BOLD);
    HDC dc = GetDC(nullptr);
    rs->bigInkHeight = DigitHeight(dc, rs->fontBig, rs->bigMetrics);
    rs->specInkHeight = DigitHeight(dc, rs->fontSpec, rs->specMetrics);
    DigitHeight(dc, rs->fontName, rs->unitMetrics);
    ReleaseDC(nullptr, dc);
}

static int ButtonReserve(UINT dpi) {
    return DpiScale(4, dpi) + 4 * DpiScale(22, dpi);
}

RECT ButtonClusterRect(int clientW, int clientH, UINT dpi) {
    int btn = DpiScale(22, dpi);
    int inset = DpiScale(4, dpi);
    RECT r;
    r.right = clientW - inset;
    r.left = clientW - ButtonReserve(dpi);
    r.top = inset;
    r.bottom = r.top + btn;
    if (r.bottom > clientH) r.bottom = clientH;
    return r;
}

HudButton HitButton(int clientW, int clientH, UINT dpi, int x, int y) {
    RECT c = ButtonClusterRect(clientW, clientH, dpi);
    if (x < c.left || x >= c.right || y < c.top || y >= c.bottom) return BTN_NONE;
    int btn = DpiScale(22, dpi);
    int i = (x - c.left) / btn;
    if (i == 0) return BTN_PIN;
    if (i == 1) return BTN_SNAP;
    if (i == 2) return BTN_HIDE;
    if (i == 3) return BTN_CLOSE;
    return BTN_NONE;
}

static COLORREF Blend(COLORREF a, COLORREF b, float t) {
    int r = (int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t);
    int g = (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t);
    int bl = (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t);
    return RGB(r, g, bl);
}

static void DrawGlyphBtn(HDC hdc, RECT r, HudButton id, COLORREF color, bool active) {
    int cx = (r.left + r.right) / 2;
    int cy = (r.top + r.bottom) / 2;
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    if (id == BTN_PIN) {
        MoveToEx(hdc, cx, cy - 6, NULL);
        LineTo(hdc, cx, cy + 6);
        MoveToEx(hdc, cx - 4, cy - 2, NULL);
        LineTo(hdc, cx + 4, cy - 2);
        if (active) {
            HBRUSH br = CreateSolidBrush(color);
            RECT d{cx - 2, cy - 6, cx + 3, cy - 2};
            FillRect(hdc, &d, br);
            DeleteObject(br);
        }
    } else if (id == BTN_SNAP) {
        Rectangle(hdc, cx - 7, cy - 3, cx - 1, cy + 5);
        Rectangle(hdc, cx + 1, cy - 5, cx + 7, cy + 3);
        if (active) {
            MoveToEx(hdc, cx - 7, cy + 6, NULL);
            LineTo(hdc, cx + 8, cy + 6);
        }
    } else if (id == BTN_HIDE) {
        MoveToEx(hdc, cx - 5, cy + 3, NULL);
        LineTo(hdc, cx + 6, cy + 3);
    } else if (id == BTN_CLOSE) {
        MoveToEx(hdc, cx - 4, cy - 4, NULL);
        LineTo(hdc, cx + 5, cy + 5);
        MoveToEx(hdc, cx + 4, cy - 4, NULL);
        LineTo(hdc, cx - 5, cy + 5);
    }
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBr);
    DeleteObject(pen);
}

static COLORREF MixStops(const int stops[][4], int n, float p) {
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    int i = 0;
    while (i < n - 2 && p > (float)stops[i + 1][0]) i++;
    float span = (float)(stops[i + 1][0] - stops[i][0]);
    float t = span > 0 ? (p - (float)stops[i][0]) / span : 0;
    int r = (int)(stops[i][1] + (stops[i + 1][1] - stops[i][1]) * t + 0.5f);
    int g = (int)(stops[i][2] + (stops[i + 1][2] - stops[i][2]) * t + 0.5f);
    int b = (int)(stops[i][3] + (stops[i + 1][3] - stops[i][3]) * t + 0.5f);
    return RGB(r, g, b);
}

COLORREF HeatColor(int pct, bool ok) {
    if (!ok) return kMuted;
    if (pct < 50) return RGB(245, 245, 245);
    static const int stops[][4] = {
        {50, 245, 245, 245}, {67, 255, 255, 0}, {83, 255, 165, 0}, {100, 255, 0, 0}
    };
    return MixStops(stops, 4, (float)pct);
}

static void DrawLine(HDC hdc, HFONT font, const wchar_t* s, int x, int y, int right, int lineH, COLORREF color) {
    if (!s || !s[0]) return;
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    RECT tr{x, y, right, y + lineH};
    DrawTextW(hdc, s, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void DrawButtons(HDC hdc, RECT cluster, const RenderState* rs) {
    float alpha = rs->btnAlpha;
    if (rs->hoverWindow && alpha < 0.75f) alpha = 0.75f;
    COLORREF base = Blend(kBg, kMuted, alpha);
    int btn = DpiScale(22, rs->dpi);
    for (int i = 0; i < 4; i++) {
        RECT br{cluster.left + i * btn, cluster.top, cluster.left + (i + 1) * btn, cluster.bottom};
        HudButton id = (HudButton)(BTN_PIN + i);
        COLORREF col = base;
        if (rs->hoverBtn == id) col = kText;
        bool active = (id == BTN_PIN && rs->topmost) || (id == BTN_SNAP && rs->snap);
        DrawGlyphBtn(hdc, br, id, col, active);
    }
}

static constexpr int kInset = 16;
static constexpr int kUnitGap = 6;

static int Measure(HDC dc, HFONT font, const wchar_t* text) {
    if (!text[0]) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &size);
    SelectObject(dc, old);
    return size.cx;
}

int MinClientWidth(HDC dc, const RenderState& rs, const LayoutText& text) {
    const UINT dpi = rs.dpi;
    const int gap = DpiScale(kUnitGap, dpi);
    const int fullPct = Measure(dc, rs.fontBig, L"100") + gap + Measure(dc, rs.fontName, L"%");
    const int decimal = Measure(dc, rs.fontBig, L"9.9");
    int widest = 0;
    for (int i = 0; i < kMetricCount; ++i) {
        const Chip& chip = text.chips[i];
        int value = Measure(dc, rs.fontBig, chip.value);
        const bool memory = i == kRam || i == kVram;
        if (memory && value < decimal) value = decimal;
        if (*chip.unit) value += gap + Measure(dc, rs.fontName, chip.unit);
        if (!memory && value < fullPct) value = fullPct;
        int spec = 0;
        for (const auto& line : chip.specs) {
            int width = Measure(dc, rs.fontSpec, line);
            if (width > spec) spec = width;
        }
        if (i == kDisk) {
            // Reserve space for the entire disk to become free.
            int width = Measure(dc, rs.fontSpec, chip.specs[1]) + Measure(dc, rs.fontSpec, L" free");
            if (width > spec) spec = width;
        }
        int inner = value + DpiScale(12, dpi) + spec;
        if (inner > widest) widest = inner;
    }
    int grid = 3 * (widest + 2 * DpiScale(kInset, dpi));
    int header = DpiScale(kHudPad, dpi) + Measure(dc, rs.fontThin, text.headerNames)
               + DpiScale(6, dpi) + ButtonReserve(dpi);
    return grid > header ? grid : header;
}

// One polygon per continuous run instead of a GDI fill call per sample.
// The right and bottom edges of the graph rectangle are exclusive.
static void DrawGraph(HDC dc, RECT r, const History& hist, Metric metric) {
    HBRUSH brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(dc, kTrack);
    FillRect(dc, &r, brush);
    SetDCPenColor(dc, kEdge);
    POINT path[2 * kHistLen + 2];
    int n = 0;
    const int width = r.right - r.left;
    const int height = r.bottom - r.top;
    const int visible = hist.count < width ? hist.count : width;
    for (int age = visible - 1; age >= 0; --age) {
        float level = hist.at(metric, age);
        if (level < 0) continue;
        int x = r.right - 1 - age;
        int y = r.bottom - ClampInt(int(level * height / 100 + 0.5f), 1, height);
        path[n++] = {x, y};
        path[n++] = {x + 1, y};
        if (age && hist.at(metric, age - 1) >= 0) continue;

        path[n] = {x + 1, r.bottom};
        path[n + 1] = {path[0].x, r.bottom};
        SetDCBrushColor(dc, kBar);
        SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, path, n + 2);
        SelectObject(dc, GetStockObject(DC_PEN));
        Polyline(dc, path, n);
        n = 0;
    }
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

static void DrawChip(HDC dc, const RenderState& rs, RECT r, const wchar_t* label,
                     const Chip& chip, const History& hist, Metric metric) {
    const UINT dpi = rs.dpi;
    const COLORREF heat = HeatColor(RoundPct(chip.level), chip.level >= 0);
    DrawLine(dc, rs.fontName, label, r.left, r.top + DpiScale(4, dpi), r.right, DpiScale(16, dpi), kLabel);
    const int y = r.top + DpiScale(18, dpi);
    const int height = DpiScale(46, dpi);
    DrawLine(dc, rs.fontBig, chip.value, r.left, y, r.right, height, heat);
    const int baseline = y + (height - rs.bigMetrics.tmHeight) / 2 + rs.bigMetrics.tmAscent;
    if (*chip.unit) {
        int x = r.left + Measure(dc, rs.fontBig, chip.value) + DpiScale(kUnitGap, dpi);
        DrawLine(dc, rs.fontName, chip.unit, x, baseline - rs.unitMetrics.tmAscent,
                 r.right, rs.unitMetrics.tmHeight, kLabel);
    }
    SelectObject(dc, rs.fontSpec);
    const int lines = chip.specs[2][0] ? 3 : 2;
    const bool temperature = metric == kGpu || metric == kCpu || metric == kDisk;
    for (int i = 0; i < lines; ++i) {
        SetTextColor(dc, temperature && i == 0 ? kText : kSpecDim);
        const int offset = (rs.bigInkHeight - rs.specInkHeight) * (lines - 1 - i) / (lines - 1);
        const int top = baseline - offset - rs.specMetrics.tmAscent;
        RECT line{r.left, top, r.right, top + rs.specMetrics.tmHeight};
        DrawTextW(dc, chip.specs[i], -1, &line, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    RECT graph{r.left, r.top + DpiScale(68, dpi), r.right, r.bottom - DpiScale(8, dpi)};
    DrawGraph(dc, graph, hist, metric);
}

static void DrawHud(HDC dc, const RECT& client, const RenderState& rs,
                    const LayoutText& text, const History& hist) {
    const UINT dpi = rs.dpi;
    const int w = client.right, h = client.bottom;
    const int pad = DpiScale(kHudPad, dpi);
    const int header = DpiScale(kHudHeader, dpi);
    const int chipHeight = DpiScale(kChipH, dpi);
    const int inset = DpiScale(kInset, dpi);
    RECT buttons = ButtonClusterRect(w, h, dpi);
    int right = buttons.left - DpiScale(6, dpi);
    auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, kBg);
    FillRect(dc, &client, brush);
    SetDCBrushColor(dc, kBorder);
    FrameRect(dc, &client, brush);
    SetBkMode(dc, TRANSPARENT);
    if (text.headerFps[0]) {
        DrawLine(dc, rs.fontFps, text.headerFps, pad, 0, right, header, kText);
        int lowX = pad + Measure(dc, rs.fontFps, text.headerFps) + DpiScale(16, dpi);
        DrawLine(dc, rs.fontThin, text.headerLow, lowX, 0, right, header, kMuted);
    } else {
        DrawLine(dc, rs.fontThin, text.headerNames, pad, 0, right, header, kMuted);
    }

    static constexpr Metric grid[] = {kGpu, kCpu, kDisk, kVram, kRam, kNet};
    static constexpr const wchar_t* labels[] = {L"GPU", L"VRAM", L"CPU", L"RAM", L"DISK", L"NET"};
    for (int n = 0; n < kMetricCount; ++n) {
        int col = n % 3;
        int y = header + (n / 3) * chipHeight;
        RECT r{col * w / 3 + inset, y, (col + 1) * w / 3 - inset, y + chipHeight};
        Metric metric = grid[n];
        DrawChip(dc, rs, r, labels[metric], text.chips[metric], hist, metric);
    }
    DrawButtons(dc, buttons, &rs);
    if (rs.snapGuide) {
        HPEN guide = CreatePen(PS_SOLID, 1, RGB(255, 196, 72));
        HGDIOBJ oldGuide = SelectObject(dc, guide);
        if (rs.snapGuide & kGuideLeft) {
            MoveToEx(dc, 0, 0, NULL);
            LineTo(dc, 0, h);
        }
        if (rs.snapGuide & kGuideRight) {
            MoveToEx(dc, w - 1, 0, NULL);
            LineTo(dc, w - 1, h);
        }
        if (rs.snapGuide & kGuideTop) {
            MoveToEx(dc, 0, 0, NULL);
            LineTo(dc, w, 0);
        }
        if (rs.snapGuide & kGuideBottom) {
            MoveToEx(dc, 0, h - 1, NULL);
            LineTo(dc, w, h - 1);
        }
        SelectObject(dc, oldGuide);
        DeleteObject(guide);
    }
}

void RenderPaint(RenderState& rs, HDC dest, const RECT& client, const LayoutText& text,
                 const History& hist) {
    int w = client.right, h = client.bottom;
    if (w <= 0 || h <= 0) return;
    if (rs.size.cx != w || rs.size.cy != h) {
        FreeBuffer(rs);
        rs.buffer = CreateCompatibleDC(dest);
        rs.bitmap = CreateCompatibleBitmap(dest, w, h);
        if (rs.buffer && rs.bitmap && SelectObject(rs.buffer, rs.bitmap)) rs.size = {w, h};
        else FreeBuffer(rs);
    }
    HDC dc = rs.buffer ? rs.buffer : dest;
    int saved = SaveDC(dc);
    DrawHud(dc, client, rs, text, hist);
    if (saved) RestoreDC(dc, saved);
    if (rs.buffer) BitBlt(dest, 0, 0, w, h, rs.buffer, 0, 0, SRCCOPY);
}
