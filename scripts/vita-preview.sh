#!/usr/bin/env bash
# Renders the Vita receiver screens on the Mac, without the console or VitaSDK.
# A vita2d shim records draw calls; render.py rasterizes them (needs Pillow).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOL="$ROOT/receiver/tools/preview"
OUT="${1:-$ROOT/build/vita-preview}"
mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -Wno-unused-parameter -I "$TOOL/inc" -I "$ROOT/receiver/src" -I "$ROOT/.deps/qrcodegen/c" -I "$ROOT/.deps/mbedtls-host/include" \
  "$ROOT/receiver/src/main_vita.c" "$ROOT/receiver/src/domain/remote_path.c" "$ROOT/receiver/src/domain/file_name.c" \
  "$ROOT/.deps/qrcodegen/c/qrcodegen.c" "$TOOL/shim.c" -o "$OUT/preview" -lm
for scene in unpaired pair paired session ready visit blocked receiving checking verifying done install replace installing error folder boot; do
  SCENE=$scene OUT="$OUT/$scene.txt" "$OUT/preview"
  python3 "$TOOL/render.py" "$OUT/$scene.txt" "$ROOT/receiver/assets/landscape.png" "$OUT/$scene.png"
  rm "$OUT/$scene.txt"
done
rm "$OUT/preview"
echo "Previews in $OUT"
