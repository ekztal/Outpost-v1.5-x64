// winhost/gamemsg.h - message boxes that open centred on the game window.
// The original's message windows are centred on its screen (C_1040_8ddc vslot29, 1040:8718: x = (screenW - w) / 2,
// y = (screenH - h) / 2) and the original ran full screen; the rebuild's frame client area stands in for that screen, so a message
// box opens centred on the game window instead of wherever Windows puts it on the monitor. Include after <windows.h>.
#pragma once
#include <windows.h>
void gameMessageBoxFrame(HWND frame);                 // the game frame whose client area message boxes centre on
int gameMessageBox(HWND owner, const char* text, const char* caption, UINT flags);
#define MessageBoxA gameMessageBox
