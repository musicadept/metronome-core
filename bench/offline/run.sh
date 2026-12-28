#!/bin/sh
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# Offline beat timing test: compile, render, compute statistics, check them. See the bench README.
#
#   bench/offline/run.sh              native and WebAssembly, 60 setups x 8 hours each, plus 3 native setups x 24 hours
#   HOURS=0.05 bench/offline/run.sh   the same with 3 minutes per setup, without the 24-hour runs
#
#   JOBS=4                 setups rendered at the same time (default: number of CPUs)
#   CXX=g++                compiler (name or path only); default clang++, or c++ if there is none
#   WASM=... WORKLET=...   files under test (default: wasm/metronome.wasm and examples/web/worklet.js)
#   OUT=...                where to create the run directory (default: bench/offline/out)
#
# Every run writes to a new directory, $OUT/run-<date>-<time>-<process id>. Nothing that already exists is touched.
#
# Needs a C++17 compiler, Node 18+ and Python 3 (standard library only). Build the WebAssembly file first: wasm/build.sh.
# Eight hours of audio in 60 setups take about 250 MB for the frame lists of both builds.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
HOURS=${HOURS:-8}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
WASM=${WASM:-$ROOT/wasm/metronome.wasm}
WORKLET=${WORKLET:-$ROOT/examples/web/worklet.js}
SECONDS_PER_RUN=$(awk "BEGIN { printf \"%d\", $HOURS * 3600 }")

[ -f "$WASM" ] || { echo "$WASM not found: run wasm/build.sh first" >&2; exit 1; }
[ -f "$WORKLET" ] || { echo "$WORKLET not found" >&2; exit 1; }
command -v node >/dev/null 2>&1 || { echo "node not found" >&2; exit 1; }
if [ -z "${CXX:-}" ]; then
  if command -v clang++ >/dev/null 2>&1; then CXX=clang++; else CXX=c++; fi
fi

PARENT=${OUT:-$HERE/out}
mkdir -p "$PARENT"
OUT=$(cd "$PARENT" && pwd)/run-$(date +%Y%m%d-%H%M%S)-$$
mkdir "$OUT" # fails if it exists
echo "run directory: $OUT"
echo "compiler: $("$CXX" --version | head -n 1); node $(node --version)"
"$CXX" -std=c++17 -O2 -Wall -Wextra -I"$ROOT/include" "$HERE/metronome_bench.cpp" "$ROOT/src/metronome_core.cpp" -o "$OUT/metronome_bench"

export OUT HERE WASM WORKLET

# render <native|wasm> <directory name> <seconds> <file with "rate bpm subdivision" lines> <result table> [--compare <raw dir>]
render() {
  kind=$1; dir=$2; secs=$3; jobs=$4; table=$5; shift 5
  mkdir -p "$OUT/raw/$dir" "$OUT/meta/$dir"
  echo "$dir: $(wc -l < "$jobs" | tr -d ' ') setups x $secs s of audio"
  if [ "$kind" = native ]; then
    # shellcheck disable=SC2016
    cmd='"$OUT/metronome_bench" --rate "$2" --bpm "$3" --sub "$4" --seconds "$1" --out "$OUT/raw/$0/$2_$3_$4" > "$OUT/meta/$0/$2_$3_$4.json"'
  else
    # shellcheck disable=SC2016
    cmd='node "$HERE/wasm_bench.mjs" --wasm "$WASM" --worklet "$WORKLET" --rate "$2" --bpm "$3" --sub "$4" --seconds "$1" --out "$OUT/raw/$0/$2_$3_$4" > "$OUT/meta/$0/$2_$3_$4.json"'
  fi
  xargs -P "$JOBS" -L 1 sh -c "$cmd" "$dir" "$secs" < "$jobs"
  while read -r r b s; do cat "$OUT/meta/$dir/${r}_${b}_${s}.json"; done < "$jobs" > "$OUT/meta/$dir.jsonl"
  python3 "$HERE/analyze.py" "$OUT/meta/$dir.jsonl" "$OUT/raw/$dir" "$table" "$@" > "$OUT/meta/$dir.txt" || { cat "$OUT/meta/$dir.txt"; exit 1; }
  tail -n 1 "$OUT/meta/$dir.txt"
}

for r in 44100 48000; do for b in 30 60 71 97 120 133 157 200 233 300; do for s in none triplets sixteenths; do echo "$r $b $s"; done; done; done > "$OUT/setups.txt"
printf '44100 97 none\n48000 133 none\n44100 233 sixteenths\n' > "$OUT/setups-24h.txt"

render native "native-${HOURS}h" "$SECONDS_PER_RUN" "$OUT/setups.txt" "$OUT/native.tsv"
render wasm "wasm-${HOURS}h" "$SECONDS_PER_RUN" "$OUT/setups.txt" "$OUT/wasm.tsv" --compare "$OUT/raw/native-${HOURS}h"
if [ "$HOURS" = 8 ]; then
  render native native-24h 86400 "$OUT/setups-24h.txt" "$OUT/native-24h-spot.tsv"
fi

python3 "$HERE/verify.py" "$OUT" --hours "$HOURS"
echo "results: $OUT"
