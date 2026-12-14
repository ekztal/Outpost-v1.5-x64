#!/bin/sh
# build_win.sh - build the rebuilt game (OUTPOSTx64.exe) and the installer (SetupX64.exe) with MinGW-w64.
# Output: build/OUTPOSTx64.exe, build/SetupX64.exe, copied to bin/.
# From a POSIX shell (WSL, Git Bash, MSYS2) in this folder:  sh build_win.sh
set -e
cd "$(dirname "$0")"
mkdir -p build

# MinGW-w64 cross compiler (WSL / Linux) or a native MinGW-w64 toolchain (MSYS2 / Git Bash)
if command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then PREFIX=x86_64-w64-mingw32-; else PREFIX=; fi
CXX="${PREFIX}g++ -std=c++17 -O2 -static -Isrc -Iwinhost"

# the game's resources (menus, dialog templates, strings, icons, cursors, RCDATA)
"${PREFIX}windres" -Iwinhost/res winhost/res/outpost.rc -O coff -o build/outpost_res.o
$CXX -mwindows src/opsim/*.cpp src/opgfx/*.cpp winhost/main.cpp winhost/gamemsg.cpp winhost/dlgscale.cpp \
    winhost/theme.cpp winhost/reports.cpp winhost/media.cpp winhost/news.cpp winhost/tilereports.cpp \
    winhost/listview.cpp winhost/helpview.cpp src/hlp/hlpfile.cpp build/outpost_res.o \
    -lcomdlg32 -lgdi32 -lshell32 -lwinmm -o build/OUTPOSTx64.exe

# SetupX64.exe: the installer (tools/setupx64.rc holds its dialog and the Outpost icon it writes out)
"${PREFIX}windres" -Iwinhost/res -Itools tools/setupx64.rc -O coff -o build/setupx64_res.o
$CXX -mwindows tools/setupx64.cpp build/setupx64_res.o -lcomctl32 -lshell32 -lole32 -luuid -o build/SetupX64.exe

mkdir -p bin && cp build/OUTPOSTx64.exe build/SetupX64.exe bin/
echo "windows build ok"
