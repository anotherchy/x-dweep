#!/usr/bin/env bash
# Build Dweep from your own install in one go: the lifter, the lift of
# Dweep.exe into game/generated/dweep, then build/main/dweep.
#
#   scripts/build.sh [install dir]        # default: game/install
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
INSTALL="$(cd "${1:-$ROOT/game/install}" && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build/main}"
GEN="$ROOT/game/generated"
JOBS="${JOBS:-8}"
X86RECOMP="$ROOT/third_party/x86recomp"

configure() {
  cmake -S "$ROOT" -B "$BUILD" -G Ninja -U '__pkg_config_checked_*' -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DRECOMP_LLVM_ROOT="${RECOMP_LLVM_ROOT:-/opt/homebrew/opt/llvm@22}" -DGAME_DIR="$INSTALL" \
    -DDWEEP_GENERATED="$GEN/dweep" -DRECOMP_UCRT=OFF > /dev/null
}

# The function and jump-table lists are for the executable sha256.txt names.
want="$(awk -F'\t' '$1 == "dweep" { print $3 }' "$ROOT/config/symbols/sha256.txt")"
have="$(shasum -a 256 "$INSTALL/Dweep.exe" | cut -d' ' -f1)"
if [ "$have" != "$want" ]; then
  echo "build: Dweep.exe is not the version config/symbols is for ($have, want $want)" >&2
  exit 1
fi

configure
cmake --build "$BUILD" --target recomp_lift -j "$JOBS"

SYM="$GEN/symbols/dweep"
mkdir -p "$SYM" "$GEN/dweep"
cp "$ROOT/config/symbols/dweep/functions.tsv" "$ROOT/config/symbols/dweep/jumptables.tsv" "$SYM/"
PATH="/opt/homebrew/opt/llvm@22/bin:$PATH" python3 -I "$X86RECOMP/tools/pe_symbols.py" \
  "$INSTALL/Dweep.exe" --out "$SYM" > /dev/null
SCRATCH="$GEN/.dweep-new"
rm -rf "$SCRATCH" && mkdir -p "$SCRATCH"
"$BUILD/x86recomp/tools/lifter/recomp_lift" --exe "$INSTALL/Dweep.exe" --symbols "$SYM" \
  --manifest "$ROOT/config/dweep.manifest" --out "$SCRATCH"
# Replace only changed files, so a rebuild recompiles only what changed.
for f in "$GEN/dweep"/*; do
  [ -e "$f" ] || continue
  [ -e "$SCRATCH/$(basename "$f")" ] || rm -f "$f"
done
for f in "$SCRATCH"/*; do
  cmp -s "$f" "$GEN/dweep/$(basename "$f")" || mv "$f" "$GEN/dweep/"
done
rm -rf "$SCRATCH"

configure   # the lifted code is there now
cmake --build "$BUILD" --target dweep -j "$JOBS"
echo "built $BUILD/dweep"
