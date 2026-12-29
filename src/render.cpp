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
    for (HFONT font : {rs->fontBig, rs->fontName, rs->fontSpec, rs->fontThin, rs->fontFps, rs->fontTip})
        if (font) DeleteObject(font);
    rs->fontBig = rs->fontName = rs->fontSpec = rs->fontThin = rs->fontFps = rs->fontTip = nullptr;
}

static void ResetSpecReserve();

void RenderSetDpi(RenderState* rs, UINT dpi) {
    ResetSpecReserve();
    RenderShutdown(rs);
    rs->dpi = dpi;
    rs->fontBig = MakeFont(dpi, 40, FW_LIGHT);
    rs->fontName = MakeFont(dpi, 12, FW_NORMAL);
    rs->fontSpec = MakeFont(dpi, 11, FW_NORMAL);
    rs->fontThin = MakeFont(dpi, 12, FW_LIGHT);
    rs->fontFps = MakeFont(dpi, 16, FW_BOLD);
    rs->fontTip = MakeFont(dpi, 10, FW_NORMAL);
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
        bool active = (id == BTN_PIN && rs->topmost) || (id == BTN_SNAP && rs->snap);
        COLORREF col = active || rs->hoverBtn == id ? kText : base;
        DrawGlyphBtn(hdc, br, id, col, active);
    }
}

static constexpr int kInset = kHudMargin;
static constexpr int kUnitGap = 6;

static int Measure(HDC dc, HFONT font, const wchar_t* text) {
    if (!text[0]) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &size);
    SelectObject(dc, old);
    return size.cx;
}

// Right edge of this section's largest value. Values below 10 GB keep one decimal,
// and "9.9" is wider than a two-digit total such as "20".
static int ValueSlot(HDC dc, const RenderState& rs, const Chip& chip, Metric metric) {
    if (metric == kRam || metric == kVram) {
        int totalGb = 0;
        int width = Measure(dc, rs.fontBig, L"9.9");
        if (swscanf_s(chip.unit, L"/ %d GB", &totalGb) == 1 && totalGb > 0) {
            wchar_t widest[16];
            if (totalGb < 10) swprintf_s(widest, L"%d.0", totalGb);
            else swprintf_s(widest, L"%d", totalGb);
            int total = Measure(dc, rs.fontBig, widest);
            if (total > width) width = total;
        }
        return width;
    }
    return Measure(dc, rs.fontBig, L"100");
}

static bool MemoryMetric(Metric metric) {
    return metric == kRam || metric == kVram;
}

// Headline width the section must keep free. A live percent reading is "100 %".
// A missing percent reading is only "N/A". Memory keeps its unit beside both.
static int HeadlineWidth(HDC dc, const RenderState& rs, const Chip& chip, Metric metric, bool missing) {
    const int gap = DpiScale(kUnitGap, rs.dpi);
    int width = missing ? Measure(dc, rs.fontBig, L"N/A") : ValueSlot(dc, rs, chip, metric);
    if (missing && !MemoryMetric(metric)) return width;
    if (MemoryMetric(metric)) {
        if (*chip.unit) width += gap + Measure(dc, rs.fontName, chip.unit);
    } else if (!missing) {
        width += gap + Measure(dc, rs.fontName, L"%");
    }
    return width;
}

static int gSpecReserve[kMetricCount]{};
static UINT gSpecDpi = 0;

static void ResetSpecReserve() {
    memset(gSpecReserve, 0, sizeof(gSpecReserve));
    gSpecDpi = 0;
}

// Spec width plus one more digit, so a clock or rate still fits after it gains a place.
static int SpecReserve(HDC dc, HFONT font, const wchar_t* text) {
    int width = Measure(dc, font, text);
    const wchar_t* digit = text;
    while (*digit && (*digit < L'0' || *digit > L'9')) ++digit;
    if (!*digit) return width;
    wchar_t wider[40];
    size_t prefix = static_cast<size_t>(digit - text);
    if (prefix + wcslen(text) + 2 >= _countof(wider)) return width;
    wmemcpy(wider, text, prefix);
    wider[prefix] = L'0';
    wcscpy_s(wider + prefix + 1, _countof(wider) - prefix - 1, digit);
    int extra = Measure(dc, font, wider);
    if (extra > width) width = extra;
    if (digit[1] == L'.') {
        wider[prefix] = L'1';
        wider[prefix + 1] = L'0';
        const wchar_t* suffix = digit + 2;
        while (*suffix >= L'0' && *suffix <= L'9') ++suffix;
        wcscpy_s(wider + prefix + 2, _countof(wider) - prefix - 2, suffix);
        extra = Measure(dc, font, wider);
        if (extra > width) width = extra;
    }
    return width;
}

static int SectionWidth(HDC dc, const RenderState& rs, const LayoutText& text, Metric metric) {
    const Chip& chip = text.chips[metric];
    if (gSpecDpi != rs.dpi) ResetSpecReserve();
    gSpecDpi = rs.dpi;
    int spec = 0;
    for (const auto& line : chip.specs) {
        int width = SpecReserve(dc, rs.fontSpec, line);
        if (width > spec) spec = width;
    }
    if (metric == kDisk) {
        // Reserve space for the entire disk to become free.
        int width = Measure(dc, rs.fontSpec, chip.specs[1]) + Measure(dc, rs.fontSpec, L" free");
        if (width > spec) spec = width;
    }
    if (spec > gSpecReserve[metric]) gSpecReserve[metric] = spec;
    spec = gSpecReserve[metric];
    int live = HeadlineWidth(dc, rs, chip, metric, false) + DpiScale(12, rs.dpi) + spec;
    // N/A is wider than the memory slot, so it may sit closer to the specs.
    int absent = HeadlineWidth(dc, rs, chip, metric, true) + DpiScale(kUnitGap, rs.dpi) + spec;
    return live > absent ? live : absent;
}

static void ColumnWidths(HDC dc, const RenderState& rs, const LayoutText& text, int cols[3]) {
    static constexpr Metric grid[] = {kGpu, kCpu, kDisk, kVram, kRam, kNet};
    cols[0] = cols[1] = cols[2] = 0;
    for (int n = 0; n < kMetricCount; ++n) {
        int width = SectionWidth(dc, rs, text, grid[n]);
        if (width > cols[n % 3]) cols[n % 3] = width;
    }
}

int MinClientWidth(HDC dc, const RenderState& rs, const LayoutText& text) {
    const UINT dpi = rs.dpi;
    int cols[3];
    ColumnWidths(dc, rs, text, cols);
    int margin = DpiScale(kHudMargin, dpi);
    int grid = 4 * margin + cols[0] + cols[1] + cols[2];
    int header = ButtonReserve(dpi) + margin;
    if (text.headerFps[0]) {
        int fps = margin + Measure(dc, rs.fontFps, text.headerFps)
                + DpiScale(16, dpi) + Measure(dc, rs.fontThin, text.headerLow)
                + DpiScale(6, dpi) + ButtonReserve(dpi);
        if (fps > header) header = fps;
    }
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
                     const Chip& chip, const History& hist, Metric metric, int nameRight,
                     int specRight, int clipBottom) {
    const UINT dpi = rs.dpi;
    const COLORREF heat = HeatColor(RoundPct(chip.level), chip.level >= 0);
    const int labelY = r.top + DpiScale(4, dpi);
    const int labelH = DpiScale(16, dpi);
    DrawLine(dc, rs.fontName, label, r.left, labelY, r.right, labelH, kText);
    if (chip.name[0]) {
        int nameX = r.left + Measure(dc, rs.fontName, label) + Measure(dc, rs.fontName, L" ");
        if (nameX < nameRight)
            DrawLine(dc, rs.fontName, chip.name, nameX, labelY, nameRight, labelH, kSpecDim);
    }
    const int y = r.top + DpiScale(18, dpi);
    const int height = DpiScale(kHeadlineH, dpi);
    const int slot = ValueSlot(dc, rs, chip, metric);
    const int textWidth = Measure(dc, rs.fontBig, chip.value);
    const int drawSlot = textWidth > slot ? textWidth : slot;
    SelectObject(dc, rs.fontBig);
    SetTextColor(dc, heat);
    const int valueRight = r.left + drawSlot;
    RECT valueRc{valueRight - drawSlot, y, valueRight, y + height};
    DrawTextW(dc, chip.value, -1, &valueRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    const int baseline = y + (height - rs.bigMetrics.tmHeight) / 2 + rs.bigMetrics.tmAscent;
    if (*chip.unit) {
        int x = r.left + drawSlot + DpiScale(kUnitGap, dpi);
        DrawLine(dc, rs.fontName, chip.unit, x, baseline - rs.unitMetrics.tmAscent,
                 r.right, rs.unitMetrics.tmHeight, kLabel);
    }
    SelectObject(dc, rs.fontSpec);
    const int lines = chip.specs[2][0] ? 3 : 2;
    const bool temperature = metric == kGpu || metric == kCpu || metric == kDisk;
    int specShift = 0;
    if (clipBottom > 0) {
        const int firstTop = baseline - (rs.bigInkHeight - rs.specInkHeight) - rs.specMetrics.tmAscent;
        const int clear = clipBottom + DpiScale(2, dpi);
        if (firstTop < clear) specShift = clear - firstTop;
    }
    for (int i = 0; i < lines; ++i) {
        SetTextColor(dc, temperature && i == 0 ? kText : kSpecDim);
        const int offset = (rs.bigInkHeight - rs.specInkHeight) * (lines - 1 - i) / (lines - 1);
        const int top = baseline - offset - rs.specMetrics.tmAscent + specShift;
        RECT line{r.left, top, specRight, top + rs.specMetrics.tmHeight};
        DrawTextW(dc, chip.specs[i], -1, &line, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    RECT graph{r.left, r.bottom - DpiScale(kHeadlineH, dpi), r.right, r.bottom};
    DrawGraph(dc, graph, hist, metric);
}

struct ChipPlace {
    RECT r;
    int nameRight;
    Metric metric;
    const wchar_t* label;
};

static void PlaceChips(HDC dc, const RenderState& rs, int w, int h, const LayoutText& text,
                       ChipPlace out[kMetricCount]) {
    static constexpr Metric grid[] = {kGpu, kCpu, kDisk, kVram, kRam, kNet};
    static constexpr const wchar_t* labels[] = {L"GPU", L"VRAM", L"CPU", L"RAM", L"DISK", L"NET"};
    const UINT dpi = rs.dpi;
    const int pad = DpiScale(kHudMargin, dpi);
    const bool fps = text.headerFps[0] != 0;
    const int header = fps ? DpiScale(kHudHeader, dpi) : 0;
    const int chipHeight = DpiScale(kChipH, dpi);
    int colW[3];
    ColumnWidths(dc, rs, text, colW);
    int extra = w - 4 * pad - colW[0] - colW[1] - colW[2];
    if (extra < 0) extra = 0;
    for (int col = 0; col < 3; ++col) colW[col] += extra / 3;
    colW[2] += extra % 3;
    RECT buttons = ButtonClusterRect(w, h, dpi);
    int clip = buttons.left - DpiScale(6, dpi);
    int left = pad;
    for (int n = 0; n < kMetricCount; ++n) {
        int col = n % 3;
        if (col == 0) left = pad;
        int y = header + (n / 3) * chipHeight;
        int rightEdge = col == 2 ? w - pad : left + colW[col];
        out[n].r = {left, y, rightEdge, y + chipHeight};
        out[n].metric = grid[n];
        out[n].label = labels[grid[n]];
        out[n].nameRight = rightEdge;
        if (!fps && grid[n] == kDisk && clip < rightEdge) out[n].nameRight = clip;
        left = rightEdge + pad;
    }
}

const wchar_t* ClippedNameAt(HDC dc, const RenderState& rs, const RECT& client,
                             const LayoutText& text, int x, int y) {
    ChipPlace chips[kMetricCount];
    PlaceChips(dc, rs, client.right, client.bottom, text, chips);
    const int labelYPad = DpiScale(4, rs.dpi);
    const int labelH = DpiScale(16, rs.dpi);
    for (const ChipPlace& chip : chips) {
        const wchar_t* name = text.chips[chip.metric].name;
        if (!name[0]) continue;
        int nameX = chip.r.left + Measure(dc, rs.fontName, chip.label) + Measure(dc, rs.fontName, L" ");
        int labelY = chip.r.top + labelYPad;
        if (x < nameX || x >= chip.nameRight || y < labelY || y >= labelY + labelH) continue;
        if (Measure(dc, rs.fontName, name) <= chip.nameRight - nameX) return nullptr;
        return name;
    }
    return nullptr;
}

static void DrawHud(HDC dc, const RECT& client, const RenderState& rs,
                    const LayoutText& text, const History& hist) {
    const UINT dpi = rs.dpi;
    const int w = client.right, h = client.bottom;
    const int pad = DpiScale(kHudMargin, dpi);
    const bool fps = text.headerFps[0] != 0;
    const int header = fps ? DpiScale(kHudHeader, dpi) : 0;
    RECT buttons = ButtonClusterRect(w, h, dpi);
    int right = buttons.left - DpiScale(6, dpi);
    ChipPlace chips[kMetricCount];
    PlaceChips(dc, rs, w, h, text, chips);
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
    }

    for (int n = 0; n < kMetricCount; ++n) {
        const ChipPlace& chip = chips[n];
        int clipBottom = 0;
        if (!fps && chip.metric == kDisk && right < chip.r.right) clipBottom = buttons.bottom;
        DrawChip(dc, rs, chip.r, chip.label, text.chips[chip.metric], hist, chip.metric,
                 chip.nameRight, chip.r.right, clipBottom);
    }
    DrawButtons(dc, buttons, &rs);
    if (rs.hoverTip[0]) {
        SelectObject(dc, rs.fontTip);
        SIZE sz{};
        GetTextExtentPoint32W(dc, rs.hoverTip, (int)wcslen(rs.hoverTip), &sz);
        int lineH = DpiScale(14, dpi);
        int tx = rs.hoverX + DpiScale(12, dpi);
        int ty = rs.hoverY + DpiScale(14, dpi);
        int boxH = lineH + 4;
        if (tx + sz.cx + 8 > w) tx = w - sz.cx - 8;
        if (ty + boxH + 2 > h) ty = rs.hoverY - boxH - 8;
        if (tx < 4) tx = 4;
        if (ty < 4) ty = 4;
        RECT box{tx - 4, ty - 2, tx + sz.cx + 4, ty + lineH + 2};
        HBRUSH br = CreateSolidBrush(RGB(16, 16, 16));
        FillRect(dc, &box, br);
        DeleteObject(br);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(48, 48, 48));
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBr = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, box.left, box.top, box.right, box.bottom);
        SelectObject(dc, oldBr);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(200, 200, 200));
        TextOutW(dc, tx, ty, rs.hoverTip, (int)wcslen(rs.hoverTip));
    }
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
