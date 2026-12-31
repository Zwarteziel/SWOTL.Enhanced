#!/bin/sh
# Cross-compile SWOTL Enhanced for Windows (x86-64) with mingw-w64 + SDL3.
set -e
CC=${CC:-x86_64-w64-mingw32-gcc}
RC=${RC:-x86_64-w64-mingw32-windres}
SDL=${SDL:-/opt/sdl3-win}
C=core
. $C/core.sh   # CORE_INC, CORE_SRC, CORE_HEADLESS_SRC
mkdir -p build/win
$RC -I src src/swotl.rc -O coff -o build/win/res.o
$CC -O2 -std=c11 -Wall -Wno-unused-function -Wno-misleading-indentation -Wno-format-truncation \
  -I$SDL/include $CORE_INC -Isrc -o build/win/SWOTL-Enhanced.exe \
  $CORE_SRC src/game.c src/hires.c src/hires_sse41.c src/light.c src/menu.c build/win/res.o \
  $SDL/lib/libSDL3.a -lm -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 \
  -lversion -luuid -ladvapi32 -lsetupapi -lshell32 -ldinput8 -mwindows -static
echo "built build/win/SWOTL-Enhanced.exe"
# test runner without a window (Linux): build/headless <gamedir> <ms> <script>
cc -O2 -w $CORE_INC -Isrc -o build/headless $CORE_HEADLESS_SRC src/game.c src/hires.c src/hires_sse41.c src/light.c src/menu.c -lm -lpthread && echo "built build/headless"
