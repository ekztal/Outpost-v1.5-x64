// winhost/theme.h - the original's colour scheme, applied to the game's own windows only.
// OUTPOST.EXE calls SetSysColors (FUN_1008_357e, table in NOTES_pass48.md): every window, dialog, control, caption and message box is
// black with green (palette 2 = 0,128,0) text and frames, a grey (128,128,128) button shadow, yellow highlighted text and olive
// (192,192,0) disabled text. SetSysColors would recolour every classic control on the desktop for the whole session, so the rebuild paints
// the same scheme per window instead: WM_CTLCOLOR* brushes for dialogs / statics / edits / lists, owner-painted push buttons, check boxes,
// radio buttons and group boxes in the Windows 3.1 shapes, the caption of captioned child windows (the main screen's panes) painted here,
// DWM caption / border colours for top-level windows (Windows 11; dark captions on Windows 10),; the game's message boxes are gamemsg.cpp's own dialog.
// OUTPOST_NOTHEME=1 leaves the Windows look (everything below then falls through to the defaults).
#pragma once
#include <windows.h>
namespace theme {
bool on();
COLORREF colour(int sysIndex);                   // the scheme's value for a COLOR_* index (GetSysColor when the theme is off)
HBRUSH brush(int sysIndex);                      // a brush of that colour (GetSysColorBrush when off)
void setPalette(COLORREF (*lookup)(int index)); // the game palette (the panes' caption pen / text are palette 0x43 active, 0x25 inactive)
void install();                                  // thread CBT hook: every top-level game window's caption gets the scheme when first activated
void window(HWND h);                             // caption / border colours for one window (child windows with a caption are painted here)
void dialogInit(HWND dlg);                       // after WM_INITDIALOG: the caption and all its button controls
void control(HWND h);                            // one BUTTON-class control (push / check / radio / group) -> the original's look
INT_PTR ctlColor(UINT msg, HDC dc, HWND ctl);    // WM_CTLCOLOR*: sets the DC colours, returns the brush (0 when off)
bool drawItem(const DRAWITEMSTRUCT* di);         // WM_DRAWITEM for a themed push button
WNDPROC buttonProc();                            // the OPButton class procedure (superclasses BUTTON)
DLGPROC wrapDialogProc(DLGPROC real);
bool dialogMessage(MSG* m);                     // IsDialogMessage for every open dialog that went through wrapDialogProc (the modeless game windows)
HFONT systemFont();                              // the bold System font of the original's non-template windows (captions, message boxes, Update)            // the dialog procedure that applies all of the above around the real one
}
