#!/bin/sh
# Needs MinGW-w64 with the posix threads (Debian and Ubuntu: g++-mingw-w64-x86-64-posix). Makes PPCCSSXX6.dll
set -e
cd "$(dirname "$0")"; mkdir -p out
for f in hook buffer trampoline hde/hde64; do x86_64-w64-mingw32-gcc-posix -O2 -c -Iminhook/include "minhook/src/$f.c" -o "out/$(basename $f).o"; done
x86_64-w64-mingw32-g++-posix -std=c++20 -O3 -s -Wall -Wextra -Wno-cast-function-type -static -shared $2 -Iminhook/include -o "${1:-PPCCSSXX6.dll}" src/plugin.cpp out/*.o -lole32 -luser32 -ldwmapi -ladvapi32 -luuid
