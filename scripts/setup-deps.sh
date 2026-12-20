#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-host}"
DEPS="$ROOT/.deps"
VERSION="3.6.2"
CHECKSUM="8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca"
QR_COMMIT="720f62bddb7226106071d4728c292cb1df519ceb"
case "$MODE" in host|vita) ;; *) echo "Usage: $0 host|vita" >&2; exit 2;; esac
mkdir -p "$DEPS"
if [[ "$MODE" == vita ]]; then
    : "${VITASDK:?Set VITASDK to your VitaSDK installation}"
    test -f "$VITASDK/share/vita.toolchain.cmake"
    if [[ ! -f "$VITASDK/arm-vita-eabi/lib/libvita2d.a" ]]; then
        echo "Install libvita2d using: $VITASDK/bin/vdpm install libvita2d" >&2
        exit 1
    fi
    if [[ ! -d "$DEPS/qrcodegen/.git" ]]; then
        git clone --depth 1 --branch v1.8.0 https://github.com/nayuki/QR-Code-generator.git "$DEPS/qrcodegen"
    fi
    test "$(git -C "$DEPS/qrcodegen" rev-parse HEAD)" = "$QR_COMMIT"
fi
PREFIX="$DEPS/mbedtls-$MODE"
if [[ -f "$PREFIX/lib/libmbedtls.a" ]]; then
    echo "Using existing mbedTLS $MODE in $PREFIX"
    exit 0
fi
TARBALL="$DEPS/mbedtls-$VERSION.tar.bz2"
if [[ ! -f "$TARBALL" ]]; then
    curl --fail --location --output "$TARBALL" "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$VERSION/mbedtls-$VERSION.tar.bz2"
fi
if command -v sha256sum >/dev/null; then
    printf '%s  %s\n' "$CHECKSUM" "$TARBALL" | sha256sum -c -
else
    printf '%s  %s\n' "$CHECKSUM" "$TARBALL" | shasum -a 256 -c -
fi
SOURCE="$DEPS/mbedtls-src-$MODE"
mkdir -p "$SOURCE"
tar -xjf "$TARBALL" -C "$SOURCE" --strip-components=1
CONFIG="$SOURCE/include/mbedtls/mbedtls_config.h"
for option in MBEDTLS_NO_PLATFORM_ENTROPY MBEDTLS_ENTROPY_HARDWARE_ALT; do
    python3 "$SOURCE/scripts/config.py" -f "$CONFIG" set "$option"
done
for option in MBEDTLS_NET_C MBEDTLS_TIMING_C MBEDTLS_HAVE_TIME_DATE MBEDTLS_HAVE_TIME MBEDTLS_ECDH_VARIANT_EVEREST_ENABLED MBEDTLS_PSA_P256M_DRIVER_ENABLED; do
    python3 "$SOURCE/scripts/config.py" -f "$CONFIG" unset "$option"
done
# Explicit host option keeps the array nonempty on macOS's Bash 3.2.
TOOLCHAIN=(-DCMAKE_BUILD_TYPE=Release)
if [[ "$MODE" == vita ]]; then
    TOOLCHAIN+=(-DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake")
fi
cmake -S "$SOURCE" -B "$DEPS/mbedtls-build-$MODE" "${TOOLCHAIN[@]}" \
    -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON \
    -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DGEN_FILES=OFF \
    -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build "$DEPS/mbedtls-build-$MODE" --parallel 4
cmake --install "$DEPS/mbedtls-build-$MODE"
