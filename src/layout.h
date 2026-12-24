#pragma once
#include "common.h"
#include "sensors.h"

static const int kHistLen = 600;
static const int kHudMargin = 8;
static const int kHudHeader = 28;
static const int kHeadlineH = 46;
static const int kChipH = 114;

enum Metric { kGpu, kVram, kCpu, kRam, kDisk, kNet, kMetricCount };
constexpr float kMissing = -1.0f;

struct Chip {
    float level = kMissing; // Percentage for heat, tray and graph; memory values display in GB.
    wchar_t value[24]{};
    wchar_t unit[24]{};
    wchar_t name[128]{};
    wchar_t specs[3][32]{};
};

struct LayoutText {
    Chip chips[kMetricCount];
    wchar_t tooltip[128]{};
    wchar_t headerFps[24]{};
    wchar_t headerLow[24]{};
};

struct History {
    float levels[kMetricCount][kHistLen]{};
    int count = 0;
    int head = 0;

    void push(const LayoutText& text);
    float at(Metric metric, int age) const {
        if (age < 0 || age >= count) return kMissing;
        return levels[metric][(head + kHistLen - 1 - age) % kHistLen];
    }
};

void FormatSnapshot(const Snapshot& s, LayoutText& out);
int FixedClientHeight(UINT dpi, bool fps);
inline int RoundPct(float level) { return static_cast<int>(level + 0.5f); }
