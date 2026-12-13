#!/bin/sh
# run.sh <test dir> <headless binary> <game dir> <ms> [extra args]
# ISO=<image or none>: for BloodNet, whose runner takes <dir> <iso> <ms> <script>
# Runs the script with a fixed clock, prints md5 of every screenshot and of the sound.
T=$(cd "$1" && pwd); BIN=$(realpath "$2"); GAME=$3; MS=$4; shift 4
W=$(mktemp -d); cd "$W"
export BNE_WAV="$W/sound.wav"
export LWAC_CLOCK=1700000000 BW_CLOCK=1700000000 SWOTL_CLOCK=1700000000 BNE_CLOCK=1700000000
export LWAC_WAV="$W/sound.wav" SWOTL_WAV="$W/sound.wav" SSE_WAV="$W/sound.wav"
# env.txt in a test folder: extra environment for that test (NAME=value per line)
[ -f "$T/env.txt" ] && export $(grep -v "^#" "$T/env.txt" | xargs)
if [ -n "$ISO" ]; then "$BIN" "$GAME" "$ISO" "$MS" "$T/script.txt" "$@"; else "$BIN" "$GAME" "$MS" "$T/script.txt" "$@"; fi > log.txt 2>&1
for f in $(ls *.ppm | sort) sound.wav; do [ -f "$f" ] && echo "$(md5sum < $f | cut -c1-32)  $f"; done
[ -n "$KEEP" ] && echo "kept: $W" || rm -rf "$W"
