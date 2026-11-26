#!/usr/bin/env bash
# Runs the game with a TEST_INPUT script (x86recomp's user32_window.cpp
# documents the commands) and captures its window after <seconds>, and
# again at each later <seconds>:<png>. For checking a change without
# touching the game: the window is not focused and ignores real input.
#   scripts/shoot.sh <input script> <out.png> <seconds> [<seconds>:<out.png> ...]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IN="$1" OUT="$2" SECS="$3"
shift 3
mkdir -p "$ROOT/game/attempts"
[ -x "$ROOT/build/winid" ] || swiftc -O "$ROOT/tools/winid.swift" -o "$ROOT/build/winid"
DWEEP_TEST_INPUT="$IN" DWEEP_TEST_FOCUS=0.5,1 DWEEP_BACKGROUND=1 "$ROOT/build/main/dweep" \
  > "$ROOT/game/attempts/shoot.log" 2>&1 &
pid=$!
shot() {
  local id
  id=$("$ROOT/build/winid" "$pid" | grep "Dweep Gold" | awk '{print $1}' | head -1)
  screencapture -x -o -l "$id" "$1"
}
elapsed=0
sleep "$SECS"; elapsed=$SECS; shot "$OUT"
for extra in "$@"; do
  t="${extra%%:*}" f="${extra#*:}"
  sleep "$(echo "$t - $elapsed" | bc)"; elapsed=$t; shot "$f"
done
kill "$pid" 2>/dev/null || true
