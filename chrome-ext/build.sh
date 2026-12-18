#!/bin/sh
# Build the extension's generated files: sqi.wasm (the C decoder) and icons/*.png (from icons/make-icons.swift).
#   ./build.sh          everything
#   ./build.sh wasm     decoder only (needs podman, or docker via CONTAINER=docker)
#   ./build.sh icons    icons only (macOS)
#   ./build.sh npm      only copy the decoder files to ../npm (the other steps that change them do this too)
set -eu
EXT=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$EXT")
what=${1:-all}

if [ "$what" = all ] || [ "$what" = wasm ]; then
  echo "• sqi.wasm"
  "${CONTAINER:-podman}" run --rm -v "$ROOT":/src:Z -w /src docker.io/emscripten/emsdk:latest \
    emcc -O3 -msimd128 sqi_codec.c -o chrome-ext/sqi.wasm --no-entry -sSTANDALONE_WASM -sALLOW_MEMORY_GROWTH \
    -sEXPORTED_FUNCTIONS=_sqi_info,_sqi_decode,_sqi_preview,_sqi_part,_sqi_decode_part,_malloc,_free
fi

if [ "$what" != icons ]; then   # the npm package needs its own copies: npm does not pack links
  echo "• npm package files"
  (cd "$EXT" && cp sqi.js parts.js worker.js swap.js sqi.wasm "$ROOT/LICENSE" "$ROOT/npm/")
fi

if [ "$what" = all ] || [ "$what" = icons ]; then
  echo "• icons"
  tmp=$(mktemp -d)
  swift "$ROOT/icons/make-icons.swift" "$tmp" >/dev/null
  mkdir -p "$EXT/icons"
  for s in 16 32 48 128; do
    sips -z $s $s "$tmp/AppIcon.iconset/icon_256x256.png" --out "$EXT/icons/$s.png" >/dev/null
  done
  rm -rf "$tmp"
fi
echo "done: load $EXT as an unpacked extension (chrome://extensions or brave://extensions, Developer mode)"
