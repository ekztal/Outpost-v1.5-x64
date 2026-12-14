// winhost/helpview.h - the rebuild's own viewer for the game's WinHelp 3.1 file (OUTHLP.HLP), used where the original
// calls WinHelp(): Windows 10/11 no longer ship WinHlp32. Commands as WinHelp: HELP_CONTEXT (1) with a |CTXOMAP id,
// HELP_CONTENTS / HELP_INDEX (3).
#pragma once
#include <windows.h>
#include <string>

namespace helpview {
void show(HWND owner, const std::string& hlpPath, unsigned command, unsigned long data);
}
