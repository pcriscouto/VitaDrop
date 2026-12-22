#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-host}"
case "$MODE" in
  host)
    "$ROOT/scripts/setup-deps.sh" host
    cmake -S "$ROOT/receiver" -B "$ROOT/build/host" -DVD_SANITIZE=ON
    cmake --build "$ROOT/build/host" --parallel 4
    ;;
  vita)
    : "${VITASDK:?Set VITASDK to your VitaSDK installation}"
    export PATH="$VITASDK/bin:$PATH"
    "$ROOT/scripts/setup-deps.sh" vita
    cmake -S "$ROOT/receiver" -B "$ROOT/build/vita" -DVD_VITA=ON -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake"
    cmake --build "$ROOT/build/vita" --parallel 4
    python3 "$ROOT/scripts/check-core-imports.py" "$ROOT/build/vita/vitadrop_core.velf"
    ;;
  *) echo "Usage: $0 host|vita" >&2; exit 2;;
esac
