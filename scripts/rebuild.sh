#!/usr/bin/env bash
# Rebuilds build/main/dweep after a change to the runtime or src/ (no new
# lift; scripts/build.sh does the whole build), printing only errors.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cmake -S "$ROOT" -B "$ROOT/build/main" -Wno-deprecated > /dev/null
cmake --build "$ROOT/build/main" --target dweep -j "${JOBS:-8}" 2>&1 | grep -E "error|FAILED" -A3 || true
