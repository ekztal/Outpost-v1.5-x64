// winhost/dlgscale.h - the original's dialog templates at the original's dialog base units.
// Every template in OUTPOST.EXE is a 16-bit DIALOG with DS_SETFONT "MS Sans Serif" 8. Windows 3.1 (and Windows 95 for a 16-bit program) maps
// its dialog units with that font's base units 7 x 13 at 96 dpi (Kyle's captures: the 361-DLU Laboratory Summary is 640 px wide, the
// 40-DLU Turns box 76 px), while Windows 10 / 11 compute 6 x 13 for the same font name (the 52-letter average), so every dialog came out
// 1/7 narrower and its texts clipped ("Launche"). The templates are therefore rescaled in memory from the font's base units on this
// system to 7 x 13 (times the dpi) before CreateDialog / DialogBox. OUTPOST_DLG_NOSCALE=1 turns it off. Include after <windows.h>.
//
// In-frame windows (pass 62, Kyle: every game window stays inside the main window, like the Planet / Site / Tile Properties panes): a dialog
// or game window whose owner is the frame (or a window inside it) is created as a WS_CHILD of the frame instead of a popup - the template's
// WS_POPUP becomes WS_CHILD | WS_CLIPSIBLINGS, the caption / close box are painted by theme.cpp as for the panes, and it is clipped to the
// frame's client area and moves with it. Placement code keeps working in screen coordinates: SetWindowPos on such a window converts the
// position to the frame's client (opSetWindowPos). Modal dialogs (DialogBox*, the message boxes, the newspaper, movies) run through
// opRunModal: a nested message loop that blocks mouse / keyboard input to the rest of the frame until opEndDialog (a child of a disabled
// owner would be disabled with it, so the owner is not disabled). Windows outside the frame (the help viewer, common dialogs) are unchanged.
#pragma once
#include <windows.h>
HWND opCreateDialogParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp);
INT_PTR opDialogBoxParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp);
HWND opCreateDialogIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp);
INT_PTR opDialogBoxIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp);
void opDialogScale(double& sx, double& sy);           // the factors applied to the template units (for pixel maths done from DLUs, e.g. MapDialogRect)
void opSetFrame(HWND frame);                          // the game frame: game windows owned by it (or by a window inside it) become its children
HWND opFrame();
HWND opParentFor(HWND owner);                         // the frame when `owner` is the frame or inside it (the window becomes a child of it), else null
DWORD opChildStyle(DWORD style);                      // WS_POPUP -> WS_CHILD | WS_CLIPSIBLINGS (DS_CENTER / DS_SYSMODAL dropped)
void opInFrame(HWND h, HWND owner);                   // mark a child created that way (SetWindowPos then takes screen coordinates); remembers the owner
HWND opOwner(HWND h);                                 // the owner the creator gave (the frame's child windows all have the frame as parent)
void opSetModalPassThrough(bool (*f)(HWND modal, const MSG& m));   // input a modal in-frame window lets through to the rest of the frame (true = deliver)
INT_PTR opRunModal(HWND h, bool (*done)(void*) = nullptr, void* ctx = nullptr, bool dialogKeys = true, bool destroy = true);   // destroy = false keeps the window (a movie overlay that plays several videos)   // until opEndDialog(h) or done(ctx); returns the EndDialog result
void opEndDialog(HWND h, INT_PTR result);
BOOL opSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags);
#define CreateDialogParamA opCreateDialogParamA
#define DialogBoxParamA opDialogBoxParamA
#define CreateDialogIndirectParamA opCreateDialogIndirectParamA
#define DialogBoxIndirectParamA opDialogBoxIndirectParamA
#define EndDialog opEndDialog
#define SetWindowPos opSetWindowPos
