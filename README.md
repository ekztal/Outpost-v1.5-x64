# Outpost 1.5 x64

A native Windows 10/11 (x64) rebuild of Sierra's *Outpost 1.51* (1994, 16-bit Windows 3.1 `OUTPOST.EXE`), made by
disassembling the original program and re-implementing it in C++ - no emulator, no VM. The rebuilt game uses the
original's screens, windows, menus, dialog boxes, controls and shortcut keys, and reads the game's own files (data
tables, bitmaps, videos, music, help, `.OPS` saves) in the original folder layout.

**No original game files are included in this repository.** To install and play you need your own copy of the Outpost
1.5 CD's extracted files (`RESOURCE.000`, `SIERRA.INF`, `BITMAPS`, `MUSIC`, `VIDEOS`); the rebuilt installer sets up a
game folder from them.

## Contents

| path | contents |
|---|---|
| `bin/OUTPOSTx64.exe` | the rebuilt game - a native 64-bit Windows executable, statically linked |
| `bin/SetupX64.exe` | the 64-bit installer (replaces the original 16-bit `SETUP.EXE`) |
| `src/opsim/` | the turn simulation, world model, save reader/writer, new game, diplomacy/trade, research, AI |
| `src/opgfx/` | bitmaps, sprite sheets, palettes, FLC video decoding, the original's asset tables |
| `src/hlp/` | WinHelp 3.1 reader for `OUTHLP.HLP` (Windows 11 has no WinHlp32) |
| `winhost/` | the Win32 game: frame, screens, dialogs, reports, tile reports, help viewer, audio/video, news |
| `winhost/res/` | the original's menus, dialog templates, strings, icons and cursors, reconstructed as Win32 resources |
| `tools/` | the installer's source (`setupx64.cpp`) and the archive reader it uses |
| `build_win.sh` | builds `OUTPOSTx64.exe` and `SetupX64.exe` with MinGW-w64 |

Only what is needed to build those two executables is here. The original game's CD data and executables are not in
this repository, and neither are the rebuild's reverse-engineering notes or test tools.

## Installing and running

`bin\SetupX64.exe` is the installer (it replaces the original 16-bit `SETUP.EXE`). It needs the extracted Outpost CD
folder and installs to `C:\SIERRA` (default) or a folder you choose:

- it extracts the game files from `RESOURCE.000` per `SIERRA.INF` into `<dest>\OUTPOST`, as the original setup did, and
  writes `LANGUAGE.INF`, `OUTPOST.ico`, `SIERRA.INF`, `OUTPOST.INI` and `outpost.IN~` beside them
- it copies the CD's `BITMAPS`, `MUSIC` and `VIDEOS` folders to `<dest>` and sets `OUTPOST.INI` `opimage=` to
  `<dest>\bitmaps;<dest>\videos;<dest>\music`
- it copies `OUTPOSTx64.exe` (the rebuilt game) into `<dest>\OUTPOST` (the original 16-bit `OUTPOST.EXE` stays there
  too), and can add a Start Menu shortcut and launch the game

Put `SetupX64.exe` (with `OUTPOSTx64.exe` next to it) into the extracted CD folder and double-click it, or run it
from `bin\` and point it at the CD folder. Command line:
`SetupX64.exe /src=<extracted CD> /dest=<install folder> /silent [/log=<file>] [/shortcut]`.
Re-running keeps the existing `OUTPOST.INI` settings and only updates `opimage=` and the files.

To run the rebuild by hand instead: copy `bin\OUTPOSTx64.exe` into the installed game folder (next to `OUTPOST.EXE`
and `OUTPOST.INI`) and run it. `OUTPOST.INI`'s `opimage=` line points at the BITMAPS / VIDEOS / MUSIC folders as in
the original install.

The controls are the original's: the right-click popups, the menus and the accelerator keys (`F1` help, `Alt+0..4`
level, `Alt+X` exit, `Alt+M` minimise, `F5` Run Multiple Turns, `Ctrl+T` Run a Turn, arrows / Shift+arrows scroll),
Save / Save As on the frame's `File` popup, and Load Game on the Program Control (title) screen. Saved games are
`.OPS` files; settings are kept in `OUTPOST.INI`, as in the original.

## Building

MinGW-w64 is needed (`x86_64-w64-mingw32-g++` and `x86_64-w64-mingw32-windres`, or on Windows the MSYS2 MinGW64
`g++` / `windres`; the script detects either). From a POSIX shell (WSL, Git Bash or MSYS2) in this folder:

    sh build_win.sh

This builds `build/OUTPOSTx64.exe` and `build/SetupX64.exe` and copies them to `bin/`. The compiler is invoked with
`-static`, so the executables have no runtime DLL dependencies beyond Windows itself.

## Notes

- Outpost is © Sierra On-Line, Inc. and its current rights holders; Outpost and its assets remain the property of
  their owners. This is an unofficial, non-commercial rebuild for preservation and study, not affiliated with or
  endorsed by them. No original game files are redistributed here.
- The rebuild is checked against the original game: its turn simulation matches the original's results turn by
  turn on the same saves, and `.OPS` saves round-trip byte for byte.
