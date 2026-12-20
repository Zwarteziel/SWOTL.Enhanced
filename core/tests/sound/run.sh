#!/bin/sh
# run.sh: the sound tests. Needs nasm and python3; the MT-32/SC-55/MOD
# engines when their libraries are there (MT32=, XMP= as in core.sh).
#  1. sndtest.asm on the core with a Sound Blaster, an MPU-401 and the OPL3's
#     second bank, the MIDI on the OPL3 player: the program's report and an
#     MD5 of the sound, compared with expected.txt.
#  2. With MT32_ROMS=<folder> / SC55_ROMS=<folder>: the same MIDI on Munt /
#     Nuked-SC55 (the report, and that the synthesizer was heard).
#  3. players.c: the OPL3 player with a MIDI file, a module made here
#     (libxmp) and an Ogg file (when oggenc is there), MD5s compared with
#     expected-players.txt.
set -e
T=$(cd "$(dirname "$0")" && pwd); C=$(cd "$T/../.." && pwd)
W=$(mktemp -d); cd "$W"
opts=""
[ -f "${MT32:-/opt/mt32emu-lin}/lib/libmt32emu.a" ] && opts="$opts mt32"
opts="$opts sc55"
[ -f "${XMP:-/opt/xmp-lin}/lib/libxmp.a" ] && opts="$opts mod"
opts="$opts ogg"
CORE_SOUND="$opts"; CORE_CPU=386; . "$C/core.sh"
core_cxx_objs g++ "$W/cxx"
cc -O2 -std=gnu11 -w $CORE_INC -I$C/sound -c "$T/profile.c" -o profile.o
for f in $CORE_HEADLESS_SRC; do cc -O2 -std=gnu11 -w $CORE_INC -c "$f" -o "$(basename "$f" .c).o"; done
g++ -o sndtest *.o $CORE_CXX_OBJ $CORE_LIBS -lm
nasm -f bin -o SNDTEST.COM "$T/sndtest.asm"
mkdir game; cp SNDTEST.COM game/
fail=0
run() { # name
  rm -f sound.wav
  (LWAC_CLOCK=1700000000 LWAC_WAV="$W/sound.wav" ./sndtest game 10000 "$T/script.txt" 0 > log-$1.txt 2>&1) || true
  grep -aE '^(SNDTEST|[A-Z0-9]+ (OK|FAILED))' log-$1.txt | tr -d '\r'
}
got=$(run opl; echo "sound $(tail -c +45 sound.wav | md5sum | cut -c1-32)")
if [ "$got" = "$(cat "$T/expected.txt")" ]; then echo "OK    sound hardware, OPL3 player"; else echo "FAIL  sound hardware, OPL3 player"; echo "$got" | diff "$T/expected.txt" - | sed 's/^/      /'; fail=1; fi
loud() { python3 -c "
import struct,sys
d=open('sound.wav','rb').read()[44:]
s=struct.unpack('<%dh'%(len(d)//2),d)
seg=s[int(44100*3.05)*2:int(44100*3.45)*2]     # 3.05-3.45 s: the chord, before the Sound Blaster plays
print(max(abs(x) for x in seg) if seg else 0)"; }
for syn in mt32 sc55; do
  dir=$([ $syn = mt32 ] && echo "${MT32_ROMS:-}" || echo "${SC55_ROMS:-}")
  [ -n "$dir" ] || { echo "skip  $syn (set $(echo $syn | tr a-z A-Z)_ROMS to a ROM folder)"; continue; }
  out=$(SNDTEST_SYNTH="$syn:$dir" run $syn); peak=$(loud)
  if echo "$out" | grep -q 'MPU OK' && [ "$peak" -gt 1000 ]; then echo "OK    $syn (peak $peak, $(grep -a '^synth:' log-$syn.txt | cut -c8-))"; else echo "FAIL  $syn (peak $peak)"; grep -a '^synth:' log-$syn.txt; fail=1; fi
done
# the players
python3 "$T/make_mod.py" test.mod
python3 "$T/make_mid.py" test.mid
command -v oggenc > /dev/null && python3 "$T/make_wav.py" tone.wav && oggenc -Q --serial 1 -q 3 -o test.ogg tone.wav || true
mkdir -p pl && for f in "$T/players.c" $C/sound/oplmus.c $C/sound/midi.c $C/sound/roms.c $C/sound/mod.c $C/sound/pcm.c $C/third_party/opl3.c; do cc -O2 -std=gnu11 -w $CORE_INC -I$C/sound -c "$f" -o pl/$(basename "$f" .c).o; done
g++ -o players pl/*.o $CORE_CXX_OBJ $CORE_LIBS -lm
got=$(./players test.mid test.mod test.ogg)
if [ "$got" = "$(cat "$T/expected-players.txt")" ]; then echo "OK    players"; else echo "FAIL  players"; echo "$got" | diff "$T/expected-players.txt" - | sed 's/^/      /'; fail=1; fi
cd /; [ -n "$KEEP" ] && echo "kept: $W" || rm -rf "$W"; exit $fail
