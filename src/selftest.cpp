#include "render.h"
#include "trayicon.h"
#include "config.h"
#include "sources.h"
#include "snap.h"

namespace {
struct Checks {
    FILE* file;
    int failures = 0;

    void operator()(const char* name, bool ok) {
        fprintf(file, "%s %s\n", ok ? "PASS" : "FAIL", name);
        if (!ok) ++failures;
    }
};

void TestSources(Checks& check) {
    // No producer processes, driver calls or system settings required.
    constexpr DWORD stride = 1324;
    BYTE data[32 + 2 * stride + 1304]{};
    DWORD header[] = {0x4D41484D, 0x20000, 32, 2, stride, 123, 1, 1304};
    memcpy(data, header, sizeof(header));
    BYTE* cpu = data + 32;
    BYTE* gpu = cpu + stride;
    float usage = 31.5f;
    memcpy(cpu, "CPU usage", sizeof("CPU usage"));
    memcpy(cpu + 1300, &usage, sizeof(usage));
    memcpy(gpu, "GPU1 usage", sizeof("GPU1 usage"));
    memcpy(gpu + 1300, &usage, sizeof(usage));
    memcpy(gpu + stride + 520, "NVIDIA Test", sizeof("NVIDIA Test"));
    Snapshot s{};
    DWORD timestamp = 0;
    check("Afterburner device and readings",
          DecodeMahm(data, sizeof(data), s, timestamp) && timestamp == 123 && s.cpuLoad.ok &&
          s.gpuLoad.ok && s.gpuLoad.v == usage && !strcmp(s.gpuName, "NVIDIA Test"));
    float absent = FLT_MAX;
    memcpy(gpu + 1300, &absent, sizeof(absent));
    check("Afterburner unavailable sentinel", DecodeMahm(data, sizeof(data), s, timestamp) && !s.gpuLoad.ok);
    check("incomplete device table ignored", !DecodeMahm(data, sizeof(data) - 1, s, timestamp));
    header[6] = header[7] = 0;
    memcpy(data, header, sizeof(header));
    check("CPU without NVIDIA", DecodeMahm(data, sizeof(data), s, timestamp) &&
          s.cpuLoad.ok && !s.gpuLoad.ok && !s.gpuName[0]);

    constexpr DWORD entrySize = 9180;
    BYTE mapping[68 + entrySize]{};
    auto put = [&](size_t offset, DWORD value) { memcpy(mapping + offset, &value, sizeof(value)); };
    put(0, 0x52545353); put(4, 0x20015); put(8, entrySize); put(12, 68); put(16, 1);
    put(68, 42); put(68 + 264, 1); put(68 + 268, 1000); put(68 + 272, 2000);
    put(68 + 276, 59); put(68 + 300, 4); put(68 + 5024, 605); put(68 + 9176, 425);
    s = {};
    check("RTSS foreground FPS and aligned 1% low", DecodeRtss(mapping, sizeof(mapping), 42, 2100, s) &&
          s.fpsOk && s.fps == 60.5f && s.fpsLowOk && s.fpsLow == 42.5f);
    put(68 + 300, 0); put(68 + 9176, 0);
    for (DWORD i = 0; i < 1000; ++i) put(68 + 924 + i * 4, 10000);
    for (DWORD i = 1000; i < 1024; ++i) put(68 + 924 + i * 4, 50000);
    s = {};
    check("RTSS 1% low from recent frame times", DecodeRtss(mapping, sizeof(mapping), 42, 2100, s) &&
          s.fpsOk && s.fpsLowOk && s.fpsLow == 20.0f);
    s = {};
    check("stale RTSS entry", DecodeRtss(mapping, sizeof(mapping), 42, 4001, s) && !s.fpsOk);
    put(8, 284);
    s = {};
    check("RTSS legacy frame interval", DecodeRtss(mapping, 68 + 284, 0, 2100, s) &&
          s.fpsOk && s.fps == 59 && !s.fpsLowOk);
    check("incomplete RTSS table ignored", !DecodeRtss(mapping, 68 + 283, 42, 2100, s));
}

void TestFormatting(Checks& check) {
    Snapshot s{};
    LayoutText text{};
    FormatSnapshot(s, text);
    check("missing data is not zero", text.chips[kGpu].level == kMissing &&
          !wcscmp(text.chips[kGpu].value, L"N/A") && !wcscmp(text.chips[kDisk].specs[2], L"N/A"));
    s.gpuLoad = OptVal(98);
    s.gpuTemp = OptVal(66);
    s.gpuCoreClock = OptVal(210);
    s.gpuMemClock = OptVal(5001);
    s.gpuBandwidthGBs = OptVal(140);
    s.gpuMemMb = OptVal(8.2f * 1024);
    s.vramTotalOk = true; s.vramTotalBytes = 20ull << 30;
    s.ramUsedMb = OptVal(12 * 1024);
    s.ramTotalOk = true; s.ramTotalBytes = 32ull << 30;
    s.ramBandwidthGBs = OptVal(92.8f);
    wcscpy_s(s.ramType, L"DDR5"); s.ramMtps = 5800;
    s.diskFreeOk = true; s.diskFreeBytes = 1234ull << 30;
    s.fpsOk = true; s.fps = 41;
    wcscpy_s(s.cpuName, L"Test CPU"); strcpy_s(s.gpuName, "Test GPU");
    FormatSnapshot(s, text);
    const auto& c = text.chips;
    check("GPU main value and unit", !wcscmp(c[kGpu].value, L"98") && !wcscmp(c[kGpu].unit, L"%"));
    check("GPU temperature and clocks", !wcscmp(c[kGpu].specs[0], L"66°") &&
          !wcscmp(c[kGpu].specs[2], L"210 MHz") && !wcscmp(c[kVram].specs[1], L"5001 MHz"));
    check("VRAM used, total and bandwidth", !wcscmp(c[kVram].value, L"8.2") &&
          !wcscmp(c[kVram].unit, L"/ 20 GB") && !wcscmp(c[kVram].specs[0], L"140 GB/s"));
    check("memory heat uses percentage", RoundPct(c[kVram].level) == 41 && c[kRam].level == 37.5f);
    check("RAM type before bandwidth", !wcscmp(c[kRam].specs[0], L"DDR5-5800") &&
          !wcscmp(c[kRam].specs[1], L"93 GB/s"));
    check("disk free space", !wcscmp(c[kDisk].specs[2], L"1234 GB free"));
    check("component names and missing low", !wcscmp(text.chips[kCpu].name, L"Test CPU") &&
          !wcscmp(text.chips[kGpu].name, L"Test GPU") &&
          !wcscmp(text.headerFps, L"41 FPS") && !wcscmp(text.headerLow, L"N/A 1%"));
    s.fpsLowOk = true; s.fpsLow = 28;
    s.gpuMemMb = OptVal(9.99f * 1024);
    FormatSnapshot(s, text);
    check("rounding and FPS low", !wcscmp(c[kVram].value, L"10") && !wcscmp(text.headerLow, L"28 FPS 1%"));
    RenderState widthRs{};
    RenderInit(&widthRs, 96);
    HDC widthScreen = GetDC(nullptr);
    HDC widthDc = CreateCompatibleDC(widthScreen);
    s.gpuLoad = OptVal(5);
    s.gpuMemMb = OptVal(1.9f * 1024);
    FormatSnapshot(s, text);
    int narrow = MinClientWidth(widthDc, widthRs, text);
    s.gpuLoad = OptVal(100);
    s.gpuMemMb = OptVal(20 * 1024);
    FormatSnapshot(s, text);
    check("figure width stays put when values grow", MinClientWidth(widthDc, widthRs, text) == narrow);
    RenderShutdown(&widthRs);
    DeleteDC(widthDc);
    ReleaseDC(nullptr, widthScreen);
    FormatSnapshot({}, text);
    check("no stale FPS or unit", !*text.headerFps && !*c[kGpu].unit);
}

void TestHistoryAndTray(Checks& check) {
    History hist{};
    LayoutText text{};
    for (int i = 0; i <= kHistLen; ++i) {
        text.chips[kRam].level = float(i % 100);
        hist.push(text);
    }
    check("history wraps in order", hist.count == kHistLen && hist.at(kRam, 0) == 0 &&
          hist.at(kRam, 1) == 99 && hist.at(kRam, kHistLen - 1) == 1 &&
          hist.at(kRam, kHistLen) == kMissing);
    text.chips[kGpu].level = 100;
    text.chips[kCpu].level = 0;
    text.chips[kRam].level = 50;
    hist.push(text);
    DWORD px[kTrayMaxSize * kTrayMaxSize];
    TrayDrawPixels(24, &hist, px);
    constexpr DWORD hot = 0xFFFF0000, white = 0xFFF5F5F5, track = 0xFF3A3A3A;
    check("tray GPU full bar", px[24 + 1] == hot && px[22 * 24 + 4] == hot);
    check("tray missing VRAM", px[24 + 7] == track && px[22 * 24 + 7] == track);
    check("tray zero CPU", px[22 * 24 + 13] == white && px[20 * 24 + 13] == track);
    check("tray half RAM", px[11 * 24 + 19] == track && px[12 * 24 + 19] == white);
    check("tray transparent gaps", !px[0] && !px[12 * 24 + 5] && !px[12 * 24 + 23]);
    bool sizesOk = true;
    for (int size = 16; size <= kTrayMaxSize; ++size) {
        TrayDrawPixels(size, &hist, px);
        int bars = 0;
        for (int i = 0; i < size; ++i) {
            int p = size * (size / 2) + i;
            if (px[p] && (!i || !px[p - 1])) ++bars;
        }
        if (bars != 4) sizesOk = false;
    }
    check("four bars at all tray sizes", sizesOk);
}

void TestDrawing(Checks& check) {
    RenderState rs{};
    RenderInit(&rs, 96);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    RECT rect{0, 0, 720, FixedClientHeight(96, false)};
    HBITMAP image = CreateCompatibleBitmap(screen, rect.right, rect.bottom);
    HGDIOBJ old = SelectObject(dc, image);
    History hist{};
    LayoutText text{};
    FormatSnapshot({}, text);
    int minimum = MinClientWidth(dc, rs, text);
    check("minimum width and fixed height", minimum > 300 && minimum <= rect.right &&
          rect.bottom == 236 && FixedClientHeight(96, true) == 264);
    RenderPaint(rs, dc, rect, text, hist);
    int gpuRight = 8;
    while (gpuRight < rect.right && GetPixel(dc, gpuRight, 100) == kTrack) ++gpuRight;
    check("empty track spans graph", GetPixel(dc, 8, 68) == kTrack && GetPixel(dc, gpuRight - 1, 113) == kTrack);
    bool naInside = true;
    const int pad = 8;
    const int chipH = 114;
    for (int n = 0; n < kMetricCount && naInside; ++n) {
        int graphY = (n / 3) * chipH + chipH - 14;
        int left = 0;
        while (left < rect.right && GetPixel(dc, left, graphY) != kTrack) ++left;
        for (int col = 0; col < n % 3; ++col) {
            while (left < rect.right && GetPixel(dc, left, graphY) == kTrack) ++left;
            while (left < rect.right && GetPixel(dc, left, graphY) != kTrack) ++left;
        }
        int top = (n / 3) * chipH;
        bool ink = false;
        for (int y = top + 22; y < top + 18 + 46; ++y) {
            for (int x = left - pad; x < left; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kBorder) naInside = false;
            }
            for (int x = left; x < left + 80; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kTrack) ink = true;
            }
        }
        if (!ink) naInside = false;
    }
    check("N/A stays inside every section", naInside);
    Snapshot missing{};
    missing.vramTotalOk = true; missing.vramTotalBytes = 20ull << 30;
    missing.ramTotalOk = true; missing.ramTotalBytes = 32ull << 30;
    FormatSnapshot(missing, text);
    RECT tight{0, 0, MinClientWidth(dc, rs, text), rect.bottom};
    RenderPaint(rs, dc, tight, text, hist);
    bool tightInside = true;
    for (int n = 0; n < kMetricCount && tightInside; ++n) {
        int graphY = (n / 3) * chipH + chipH - 14;
        int left = 0;
        while (left < tight.right && GetPixel(dc, left, graphY) != kTrack) ++left;
        for (int col = 0; col < n % 3; ++col) {
            while (left < tight.right && GetPixel(dc, left, graphY) == kTrack) ++left;
            while (left < tight.right && GetPixel(dc, left, graphY) != kTrack) ++left;
        }
        int right = left;
        while (right < tight.right && GetPixel(dc, right, graphY) == kTrack) ++right;
        int top = (n / 3) * chipH;
        bool ink = false;
        for (int y = top + 22; y < top + 18 + 46; ++y) {
            for (int x = left - pad; x < left; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kBorder) tightInside = false;
            }
            for (int x = left; x < left + 80 && x < right; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kTrack) ink = true;
            }
            if (right < tight.right) {
                for (int x = right; x < right + pad && x < tight.right; ++x) {
                    COLORREF px = GetPixel(dc, x, y);
                    if (px != kBg && px != kBorder) tightInside = false;
                }
            }
        }
        if (!ink) tightInside = false;
    }
    check("N/A fits every section at minimum width", tightInside);
    FormatSnapshot({}, text);
    text.chips[kGpu].level = 50;
    hist.push(text);
    text.chips[kGpu].level = kMissing;
    hist.push(text);
    text.chips[kGpu].level = 100;
    hist.push(text);
    RenderPaint(rs, dc, rect, text, hist);
    gpuRight = 8;
    while (gpuRight < rect.right && GetPixel(dc, gpuRight, 100) != kBg) ++gpuRight;
    check("one pixel per sample, no line across missing data",
          GetPixel(dc, gpuRight - 3, 91) == kEdge && GetPixel(dc, gpuRight - 2, 91) == kTrack &&
          GetPixel(dc, gpuRight - 1, 68) == kEdge && GetPixel(dc, gpuRight, 68) == kBg);
    check("graph fill stays grey through the newest sample", GetPixel(dc, gpuRight - 3, 100) == kBar &&
          GetPixel(dc, gpuRight - 1, 100) == kBar);
    check("pure heat colours", HeatColor(67, true) == RGB(255, 255, 0) &&
          HeatColor(83, true) == RGB(255, 165, 0) && HeatColor(100, true) == RGB(255, 0, 0));
    RenderSetDpi(&rs, 144);
    check("DPI reflow preserves history", FixedClientHeight(144, false) == 354 &&
          MinClientWidth(dc, rs, text) > minimum && hist.count == 3);
    FormatSnapshot(missing, text);
    RECT hi{0, 0, MinClientWidth(dc, rs, text), FixedClientHeight(144, false)};
    HBITMAP hiImage = CreateCompatibleBitmap(screen, hi.right, hi.bottom);
    SelectObject(dc, hiImage);
    RenderPaint(rs, dc, hi, text, hist);
    bool hiInside = hi.right > 0;
    const int hiPad = 12;
    const int hiChip = 171;
    for (int n = 0; n < kMetricCount && hiInside; ++n) {
        int graphY = (n / 3) * hiChip + hiChip - 20;
        int left = 0;
        while (left < hi.right && (GetPixel(dc, left, graphY) == kBg || GetPixel(dc, left, graphY) == kBorder)) ++left;
        for (int col = 0; col < n % 3; ++col) {
            while (left < hi.right && GetPixel(dc, left, graphY) != kBg) ++left;
            while (left < hi.right && GetPixel(dc, left, graphY) == kBg) ++left;
        }
        int top = (n / 3) * hiChip;
        bool ink = false;
        for (int y = top + 33; y < top + 27 + 69; ++y) {
            for (int x = left - hiPad; x < left; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kBorder) hiInside = false;
            }
            for (int x = left; x < left + 120; ++x) {
                COLORREF px = GetPixel(dc, x, y);
                if (px != kBg && px != kTrack) ink = true;
            }
        }
        if (!ink) hiInside = false;
    }
    check("N/A fits every section at 150% DPI", hiInside);
    SelectObject(dc, image);
    DeleteObject(hiImage);
    RenderShutdown(&rs);
    SelectObject(dc, old);
    DeleteObject(image);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    RECT off{-40000, -40000, -39900, -39960};
    ConfigClampRect(&off);
    check("clamp to a real monitor", MonitorFromRect(&off, MONITOR_DEFAULTTONULL) != nullptr);

    const HudButton expected[] = {BTN_PIN, BTN_SNAP, BTN_HIDE, BTN_CLOSE};
    const int idleH = FixedClientHeight(96, false);
    RECT buttons = ButtonClusterRect(720, idleH, 96);
    int step = 22;
    int y = buttons.top + step / 2;
    bool hits = true;
    for (int i = 0; i < 4; ++i) {
        int x = buttons.left + i * step;
        hits = hits && HitButton(720, idleH, 96, x, y) == expected[i] &&
               HitButton(720, idleH, 96, x + step - 1, y) == expected[i];
    }
    check("pin, snap, hide and close hit zones", hits && HitButton(720, idleH, 96, buttons.right, y) == BTN_NONE);

    RenderState nameRs{};
    RenderInit(&nameRs, 96);
    HDC nameScreen = GetDC(nullptr);
    HDC nameDc = CreateCompatibleDC(nameScreen);
    LayoutText nameText{};
    wcscpy_s(nameText.chips[kGpu].name, L"NVIDIA RTX 4000 SFF Ada Generation");
    wcscpy_s(nameText.chips[kNet].name, L"Ethernet");
    RECT nameClient{0, 0, 480, idleH};
    const wchar_t* clipped = ClippedNameAt(nameDc, nameRs, nameClient, nameText, 80, 10);
    const wchar_t* fits = ClippedNameAt(nameDc, nameRs, nameClient, nameText, 360, 124);
    const wchar_t* heading = ClippedNameAt(nameDc, nameRs, nameClient, nameText, 12, 10);
    check("clipped name hover returns the full name", clipped && !wcscmp(clipped, nameText.chips[kGpu].name));
    check("complete name and heading have no tooltip", !fits && !heading);
    RenderShutdown(&nameRs);
    DeleteDC(nameDc);
    ReleaseDC(nullptr, nameScreen);

    RenderState buttonsRs{};
    RenderInit(&buttonsRs, 96);
    HDC buttonScreen = GetDC(nullptr);
    HDC buttonDc = CreateCompatibleDC(buttonScreen);
    HBITMAP buttonImage = CreateCompatibleBitmap(buttonScreen, 720, idleH);
    HGDIOBJ oldButton = SelectObject(buttonDc, buttonImage);
    RECT buttonClient{0, 0, 720, idleH};
    LayoutText buttonText{};
    FormatSnapshot({}, buttonText);
    History buttonHist{};
    buttonsRs.btnAlpha = 0.55f;
    buttonsRs.topmost = true;
    buttonsRs.snap = true;
    RenderPaint(buttonsRs, buttonDc, buttonClient, buttonText, buttonHist);
    COLORREF pinOn = GetPixel(buttonDc, buttons.left + 11, buttons.top + 11);
    COLORREF snapOn = GetPixel(buttonDc, buttons.left + 22 + 11, buttons.top + 17);
    COLORREF hideIdle = GetPixel(buttonDc, buttons.left + 44 + 11, buttons.top + 14);
    buttonsRs.topmost = false;
    buttonsRs.snap = false;
    RenderPaint(buttonsRs, buttonDc, buttonClient, buttonText, buttonHist);
    COLORREF pinOff = GetPixel(buttonDc, buttons.left + 11, buttons.top + 11);
    COLORREF snapOff = GetPixel(buttonDc, buttons.left + 22 + 4, buttons.top + 11);
    check("pin and snap are white when on", pinOn == kText && snapOn == kText);
    check("pin and snap match the other buttons when off", pinOff == hideIdle && snapOff == hideIdle && hideIdle != kText);
    RenderShutdown(&buttonsRs);
    SelectObject(buttonDc, oldButton);
    DeleteObject(buttonImage);
    DeleteDC(buttonDc);
    ReleaseDC(nullptr, buttonScreen);

    SnapTargets targets;
    RECT work{-1920, 0, 0, 1040};
    RECT snap{-1913, 730, -1513, 1030};
    int guides = targets.Adjust(snap, 0, 200, 96, &work);
    check("snap to a desktop corner", guides == (kGuideLeft | kGuideBottom) &&
          snap.left == -1920 && snap.bottom == 1040 && snap.right - snap.left == 400);
    targets.windows.push_back({0, 0, 891, 408});
    snap = {8, 418, 708, 760};
    guides = targets.Adjust(snap, 0, 200, 96, nullptr);
    check("snap beside another window", guides == (kGuideLeft | kGuideTop) && snap.left == 0 && snap.top == 408);
    snap = {3000, 418, 3700, 760};
    check("distant window does not pull the HUD", targets.Adjust(snap, 0, 200, 96, nullptr) == 0 && snap.top == 418);
    snap = {100, 408, 980, 750};
    check("resize snaps to a matching width", targets.Adjust(snap, WMSZ_RIGHT, 200, 96, nullptr) == kGuideRight &&
          snap.left == 100 && snap.right == 991);
    snap = {699, 408, 900, 750};
    check("snap stays above the minimum width", !targets.Adjust(snap, WMSZ_RIGHT, 200, 96, nullptr) && snap.right == 900);
}
} // namespace

int RunSelfTest() {
    wchar_t out[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, out, MAX_PATH);
    if (!n || n >= MAX_PATH) return 1;
    wchar_t* slash = wcsrchr(out, L'\\');
    constexpr wchar_t name[] = L"sys-monitor-selftest.txt";
    if (!slash || slash + 1 - out + _countof(name) > MAX_PATH) return 1;
    memcpy(slash + 1, name, sizeof(name));

    FILE* f = NULL;
    _wfopen_s(&f, out, L"w");
    if (!f) return 1;
    Checks check{f};
    TestSources(check);
    TestFormatting(check);
    TestHistoryAndTray(check);
    TestDrawing(check);
    fprintf(f, "%s\n", check.failures ? "FAILED" : "OK");
    return fclose(f) || check.failures ? 1 : 0;
}
