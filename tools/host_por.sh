#!/usr/bin/env bash
# Fetch + build the reference POORIA compiler (por) if needed.
# Usage: tools/host_por.sh <output-path>
# Prints the absolute path to the built `por` binary on stdout.
set -euo pipefail
cd "$(dirname "$0")/.." || exit 1

OUT="${1:-$PWD/tools/build/por}"
OUT="$(mkdir -p "$(dirname "$OUT")" && cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")"

POR_REF="${POORIA_REF:-b52ee819d0db11346a1edef8ec707cb721896152}"
POR_REPO="${POORIA_REPO:-https://github.com/xpoorib/pooria-language.git}"

if [ -x "$OUT" ]; then
  echo "$OUT"
  exit 0
fi

CACHE="${POORIA_CACHE:-$PWD/tools/build/pooria-language}"
if [ ! -d "$CACHE/.git" ]; then
  mkdir -p "$(dirname "$CACHE")"
  git clone --depth 1 "$POR_REPO" "$CACHE" >/dev/null 2>&1
fi
git -C "$CACHE" fetch --depth 1 origin "$POR_REF" >/dev/null 2>&1 || true
git -C "$CACHE" checkout -q "$POR_REF" || true
make -C "$CACHE" -j"$(nproc)" >/dev/null
cp "$CACHE/por" "$OUT"
chmod +x "$OUT"
echo "$OUT"
