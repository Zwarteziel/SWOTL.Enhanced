# ZWZ.DOS.Enhanced.Core - the core's source files and include paths, for a
# game repository's build.sh. Source it with the core's folder in C:
#   C=core; . $C/core.sh
#   $CC ... $CORE_INC -Isrc $CORE_SRC src/game.c ...
#   cc ... $CORE_INC -Isrc $CORE_HEADLESS_SRC src/game.c ...   (test runner, no SDL)
# GPL-3.0-or-later.
C=${C:-core}
CORE_INC="-I$C -I$C/host -I$C/pc"
CORE_PC_SRC="$C/pc/machine.c $C/pc/hle.c $C/pc/cpu.c $C/third_party/opl3.c"
CORE_HOST_SRC="$C/host/frontend.c $C/host/crt_gl.c $C/host/recorder.c"
CORE_SRC="$CORE_HOST_SRC $CORE_PC_SRC"
CORE_HEADLESS_SRC="$C/tools/headless.c $CORE_PC_SRC"
