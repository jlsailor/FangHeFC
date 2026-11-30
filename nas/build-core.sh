#!/bin/sh
# Rebuild with wasi-sdk or set WASI_CC and WASI_AR to equivalent target tools.
set -eu
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
cc=${WASI_CC:-${WASI_SDK_PATH:-/opt/wasi-sdk}/bin/clang}
ar=${WASI_AR:-${WASI_SDK_PATH:-/opt/wasi-sdk}/bin/llvm-ar}
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
cp -R "$base/../core" "$build/core"
find "$build/core" -name '*.o' -delete
make -C "$build/core" -f "$base/wasm.mk" -j"${JOBS:-4}" CC="$cc" AR="$ar"
"$cc" -O2 -mexec-model=reactor -I"$build/core/src/drivers/libretro/libretro-common/include" \
    "$base/bridge.c" "$build/core/libfceumm.a" -lm \
    -Wl,--wrap=close -Wl,-z,stack-size=1048576 -Wl,--max-memory=268435456 -Wl,--strip-all \
    -Wl,--export=malloc -Wl,--export=free -o "$build/core.wasm"
cp "$build/core.wasm" "$base/static/core.wasm"
