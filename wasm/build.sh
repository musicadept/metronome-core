#!/bin/sh
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# Compiles the metronome core to wasm/metronome.wasm with Emscripten. Usage: wasm/build.sh [output file]
#
# The result is a standalone .wasm without Emscripten's JavaScript glue. An AudioWorklet has no fetch, so the page
# fetches the bytes and hands them to the audio thread, which instantiates them (see examples/web/worklet.js).
# Only the functions listed below are exported; export_wav, which writes files, is dropped by the linker.
# -O2 without -ffast-math: the results have to match the native build. Memory starts at 1 MB and grows when sounds are loaded.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/wasm/metronome.wasm}
command -v em++ >/dev/null 2>&1 || { echo "em++ not found: install Emscripten first" >&2; exit 1; }

exported="_malloc,_free"
for f in create destroy set_sound set_slot start start_pattern set_beat_limit finished next_beat_frames render; do
  exported="$exported,_metronome_core_$f"
done
em++ -std=c++17 -O2 -fno-exceptions -fno-rtti \
  -I"$ROOT/include" "$ROOT/src/metronome_core.cpp" \
  --no-entry -sSTANDALONE_WASM=1 \
  -sINITIAL_MEMORY=1048576 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=65536 \
  -sEXPORTED_FUNCTIONS="$exported" \
  -o "$OUT"
if command -v sha256sum >/dev/null 2>&1; then sha256sum "$OUT"; else shasum -a 256 "$OUT"; fi
