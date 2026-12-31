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
CORE_INC="-I$C -I$C/host -I$C/pc -I$C/sound"
if [ "${CORE_CPU:-}" = "386" ]; then
  CORE_INC="$CORE_INC -DCORE_CPU386"; CORE_CPU_SRC="$C/pc/cpu386.c"
else
  CORE_CPU_SRC="$C/pc/cpu86.c"
fi
CORE_PC_SRC="$C/pc/machine.c $C/pc/hle.c $C/pc/ems.c $C/pc/iso9660.c $C/pc/dots.c $C/pc/sprites.c $C/pc/worker.c $CORE_CPU_SRC $C/third_party/opl3.c"
CORE_HOST_SRC="$C/host/frontend.c $C/host/crt_gl.c $C/host/recorder.c $C/host/menu.c"
CORE_SRC="$CORE_HOST_SRC $CORE_PC_SRC"
CORE_HEADLESS_SRC="$C/tools/headless.c $CORE_PC_SRC"
# Sound (set CORE_SOUND before sourcing, a list of: mt32 sc55 mod ogg mp3).
# The MIDI layer (sound/midi.c), the OPL3 player and recorded sound are
# always there; each option adds one engine:
#   mt32  Munt (libmt32emu, LGPL-2.1+): MT32=/opt/mt32emu-win (or -lin)
#   sc55  Nuked-SC55 (GPL-2.0-or-later, C++, in third_party/nuked-sc55)
#   mod   libxmp (MIT): XMP=/opt/xmp-win (or -lin)
#   ogg   stb_vorbis (public domain, in third_party)
#   mp3   dr_mp3 (public domain or MIT-0, in third_party): streamed music
# CORE_LIBS: the libraries to link; with mt32 or sc55 the program has C++ in
# it: link with g++ (CORE_LINK_CXX=1), and build the C++ files first with
#   core_cxx_objs <c++ compiler> <object folder>   (sets CORE_CXX_OBJ)
CORE_SOUND_SRC="$C/sound/midi.c $C/sound/roms.c $C/sound/oplmus.c $C/sound/pcm.c $C/sound/mod.c $C/sound/stream.c"
CORE_LIBS=""; CORE_CXX_SRC=""; CORE_CXX_OBJ=""; CORE_LINK_CXX=0
for o in ${CORE_SOUND:-}; do
  case $o in
    mt32) CORE_INC="$CORE_INC -DCORE_MT32 -I${MT32:-/opt/mt32emu-lin}/include"; CORE_LIBS="$CORE_LIBS ${MT32:-/opt/mt32emu-lin}/lib/libmt32emu.a"; CORE_LINK_CXX=1 ;;
    sc55) CORE_INC="$CORE_INC -DCORE_SC55"; CORE_CXX_SRC="$CORE_CXX_SRC $(ls $C/third_party/nuked-sc55/*.cpp | tr '\n' ' ')"; CORE_LINK_CXX=1 ;;
    mod)  CORE_INC="$CORE_INC -DCORE_MOD -DLIBXMP_STATIC -I${XMP:-/opt/xmp-lin}/include"; CORE_LIBS="$CORE_LIBS ${XMP:-/opt/xmp-lin}/lib/libxmp.a" ;;
    ogg)  CORE_INC="$CORE_INC -DCORE_OGG" ;;
    mp3)  CORE_INC="$CORE_INC -DCORE_MP3" ;;
    *) echo "core.sh: unknown CORE_SOUND option '$o'" >&2 ;;
  esac
done
core_cxx_objs() {
  mkdir -p "$2"; CORE_CXX_OBJ=""
  for f in $CORE_CXX_SRC; do
    o="$2/$(basename "$f" .cpp).o"
    [ "$o" -nt "$f" ] || "$1" -O2 -std=c++17 -w -I$C/third_party/nuked-sc55 -c "$f" -o "$o" || return 1
    CORE_CXX_OBJ="$CORE_CXX_OBJ $o"
  done
}
CORE_PC_SRC="$CORE_PC_SRC $CORE_SOUND_SRC"
CORE_SRC="$CORE_HOST_SRC $CORE_PC_SRC"
CORE_HEADLESS_SRC="$C/tools/headless.c $CORE_PC_SRC"
