#!/bin/sh
# check.sh [name...]: run the regression tests (all, or those named) and compare
# with expected.txt. GAMES = folder with the game files (default /home/claude/games).
R=$(cd "$(dirname "$0")" && pwd); GAMES=${GAMES:?set GAMES to the folder with the game files}; BINDIR=${BINDIR:-$R/bin}
fail=0
grep -v '^#' "$R/tests.txt" | while IFS='|' read name bin dir ms iso extra; do
  name=$(echo $name); bin=$(echo $bin); dir=$(echo "$dir" | sed 's/^ *//;s/ *$//'); ms=$(echo $ms); iso=$(echo "$iso" | sed 's/^ *//;s/ *$//')
  [ -z "$name" ] && continue
  if [ $# -gt 0 ] && ! echo " $* " | grep -q " $name "; then continue; fi
  if [ "$iso" = "-" ]; then unset ISO; elif [ "$iso" = "none" ]; then export ISO=none; else export ISO="$GAMES/$iso"; fi
  out=$("$R/run.sh" "$R/$name" "$BINDIR/$bin" "$GAMES/$dir" $ms $extra)
  if echo "$out" | diff -q - "$R/$name/expected.txt" > /dev/null; then echo "OK    $name"
  else echo "FAIL  $name"; echo "$out" | diff "$R/$name/expected.txt" - | sed 's/^/      /'; fi
done
