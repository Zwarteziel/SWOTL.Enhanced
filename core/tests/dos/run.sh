#!/bin/sh
# run.sh: build and run the DOS test (EXEC, EMS, CD-ROM/MSCDEX, the mouse
# event handler, files and the overlay folder) on the 8086, 286 and 386
# models, with everything switched on, and on the 286 with nothing switched
# on. Needs nasm and xorriso. Prints OK or the difference.
set -e
T=$(cd "$(dirname "$0")" && pwd); C=$(cd "$T/../.." && pwd)
W=$(mktemp -d); cd "$W"
nasm -f bin -o DOSTEST.COM "$T/dostest.asm"; nasm -f bin -o CHILD.COM "$T/child.asm"
mkdir -p cd/DOCS game/SAVES; printf 'HELLO FROM THE CD' > cd/DOCS/HELLO.TXT
cp DOSTEST.COM CHILD.COM game/
xorriso -as mkisofs -quiet -V TESTCD -o test.iso cd > /dev/null 2>&1
fail=0
run() { # name cpu on|off
  ( if [ "$2" = 386 ]; then CORE_CPU=386; fi; . "$C/core.sh"; D=""; [ "$2" = 8086 ] && D=-DDOSTEST_8086
    cc -O2 -std=gnu11 -w $CORE_INC $D -o dt-$1 $CORE_HEADLESS_SRC "$T/profile.c" -lm )
  rm -rf r-$1; mkdir r-$1; cp -r game r-$1/; mkdir r-$1/ovl
  if [ "$3" = on ]; then export DOSTEST_EMS=1 DOSTEST_ISO="$W/test.iso" DOSTEST_OVERLAY="$W/r-$1/ovl"; else unset DOSTEST_EMS DOSTEST_ISO DOSTEST_OVERLAY; fi
  (cd r-$1 && LWAC_CLOCK=1700000000 ../dt-$1 game 10000 "$T/script.txt" 0 > log.txt 2>&1)
  got=$(grep -aE '^(CHILD|DOSTEST|[A-Z]+ (OK|FAILED))' r-$1/log.txt | tr -d '\r')
  [ "$3" = on ] && got="$got
overlay: $(cd r-$1/ovl && find . -type f | sort | tr '\n' ' ')" || got="$got
game: $(cd r-$1/game/SAVES && ls | tr '\n' ' ')"
  if [ "$got" = "$(cat "$T/expected-$3.txt")" ]; then echo "OK    $1"; else echo "FAIL  $1"; echo "$got" | diff "$T/expected-$3.txt" - | sed 's/^/      /'; fail=1; fi
}
run 8086 8086 on; run 286 286 on; run 386 386 on; run 286-off 286 off
cd /; rm -rf "$W"; exit $fail
