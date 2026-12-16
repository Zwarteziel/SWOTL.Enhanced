# ZWZ.DOS.Enhanced.Core - the core's source files and include paths (with the
# defines they need), for a game repository's build.sh. Source it with the
# core's folder in C:
#   C=core; . $C/core.sh
#   $CC ... $CORE_INC -Isrc $CORE_SRC src/game.c ...
#   cc ... $CORE_INC -Isrc $CORE_HEADLESS_SRC src/game.c ...   (test runner, no SDL)
# GPL-3.0-or-later.
# The processor: CORE_CPU=386 (set before sourcing) for the 80386 interpreter;
# otherwise the 8086/286 one (GameInfo.cpu_model: CPU_286 or CPU_8086).
C=${C:-core}
CORE_INC="-I$C -I$C/host -I$C/pc"
if [ "${CORE_CPU:-}" = "386" ]; then
  CORE_INC="$CORE_INC -DCORE_CPU386"; CORE_CPU_SRC="$C/pc/cpu386.c"
else
  CORE_CPU_SRC="$C/pc/cpu86.c"
fi
CORE_PC_SRC="$C/pc/machine.c $C/pc/hle.c $C/pc/ems.c $C/pc/iso9660.c $CORE_CPU_SRC $C/third_party/opl3.c"
CORE_HOST_SRC="$C/host/frontend.c $C/host/crt_gl.c $C/host/recorder.c"
CORE_SRC="$CORE_HOST_SRC $CORE_PC_SRC"
CORE_HEADLESS_SRC="$C/tools/headless.c $CORE_PC_SRC"
