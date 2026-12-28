#!/bin/sh
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# Tests analyze_recording.py on simulated recordings with known answers. No speakers or microphone involved.
# Every run writes to a new directory, $OUT/run-<date>-<time>-<process id>, by default under bench/recording/out/selftest.
# Needs a C++17 compiler (CXX=... to choose one) and Python 3 with numpy. Writes about 1.2 GB per run.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
PARENT=${OUT:-$HERE/out/selftest}
if [ -z "${CXX:-}" ]; then
  if command -v clang++ >/dev/null 2>&1; then CXX=clang++; else CXX=c++; fi
fi
python3 -c 'import numpy' 2>/dev/null || { echo "needs numpy: pip3 install numpy" >&2; exit 1; }
mkdir -p "$PARENT"
OUT=$(cd "$PARENT" && pwd)/run-$(date +%Y%m%d-%H%M%S)-$$
mkdir "$OUT" # fails if it exists
"$CXX" -std=c++17 -O2 -I"$ROOT/include" "$ROOT/bench/offline/metronome_bench.cpp" "$ROOT/src/metronome_core.cpp" -o "$OUT/metronome_bench"
python3 "$HERE/selftest_recording.py" "$OUT/metronome_bench" "$ROOT/sounds" "$OUT" "$OUT/recording-selftest.json"
echo "results: $OUT/recording-selftest.json"
