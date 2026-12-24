#pragma once
#include "common.h"

struct Config {
    int x, y, w, h;
    bool hasPos;
    bool topmost;
    bool clickthrough;
    float pollHz;
    wchar_t iniPath[MAX_PATH];
};

void ConfigLoad(Config* c);
void ConfigSave(const Config* c);
bool AutostartIsEnabled();
bool AutostartSet(bool enable);
void ConfigDefaultRect(RECT* out, UINT dpi);
void ConfigClampRect(RECT* r);
