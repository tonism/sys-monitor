#pragma once
#include "common.h"
#include "layout.h"

static const int kTrayMaxSize = 64;

bool TrayAdd(HWND hwnd, HICON icon, const wchar_t* tip);
void TrayRemove(HWND hwnd);
bool TrayUpdate(HWND hwnd, HICON icon, const wchar_t* tip);
int TrayIconSize();
void TrayDrawPixels(int size, const History* h, DWORD* px);
HICON TrayMakeIcon(int size, const DWORD* px);
void TrayShowMenu(HWND hwnd, bool visible, bool topmost, bool clickthrough, bool autostart);
