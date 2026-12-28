#!/bin/bash
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# Runs all four methods in all scenes, then the statistics. About 55 minutes, silent throughout. Every run writes to a new
# directory, $OUT/run-<date>-<time>-<process id>. Nothing that already exists is touched, least of all the archived runs
# in data/ and results/.
#
#   SECONDS_EACH=300 REPS=2 JOBS=6
#   SCENES="idle busy"   only these scenes (default: idle busy bg-audible bg-throttled; D runs only idle and busy)
#   DEVICE_CHECK=0       skip the three spot checks on the clock of the real audio device
#   CHROME=...           Chromium executable (default: the one installed by Playwright)
#   OUT=...              where to create the run directory (default: bench/timer-baseline/out)
#
# D uses examples/web and needs wasm/metronome.wasm (wasm/build.sh). Without it the script stops: a comparison with one
# method missing would be misleading.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
S="${SECONDS_EACH:-300}"; R="${REPS:-2}"; J="${JOBS:-6}"; SCENES="${SCENES:-idle busy bg-audible bg-throttled}"
[ -f "$HERE/../../wasm/metronome.wasm" ] || { echo "wasm/metronome.wasm not found: method D cannot run. Build it with wasm/build.sh first." >&2; exit 1; }
PARENT="${OUT:-$HERE/out}"
mkdir -p "$PARENT"
OUT="$(cd "$PARENT" && pwd)/run-$(date +%Y%m%d-%H%M%S)-$$"
mkdir "$OUT" # fails if it exists
mkdir "$OUT/data" "$OUT/results"
echo "run directory: $OUT"
cd "$HERE"
{
  for rep in $(seq "$R"); do for bpm in 120 97; do for scene in $SCENES; do
    for impl in A B C; do echo "$impl $bpm $scene $rep"; done
    case $scene in idle|busy) echo "D $bpm $scene $rep" ;; esac
  done; done; done
  if [ "${DEVICE_CHECK:-1}" = 1 ]; then for impl in A B C; do echo "$impl 97 idle 1 --device"; done; fi
} > "$OUT/jobs.txt"
KEEP=(); command -v caffeinate >/dev/null && KEEP=(caffeinate -i)
${KEEP[@]+"${KEEP[@]}"} xargs -P "$J" -L 1 sh -c 'node drive.mjs --impl "$2" --bpm "$3" --scene "$4" --rep "$5" $6 --seconds "$0" --out "$1/data/$2-$3-$4$6-r$5.json"' "$S" "$OUT" < "$OUT/jobs.txt"
want=$(wc -l < "$OUT/jobs.txt" | tr -d ' '); got=$(find "$OUT/data" -name '*.json' | wc -l | tr -d ' ')
[ "$want" = "$got" ] || { echo "$got of $want runs finished" >&2; exit 1; }
python3 analyze.py "$OUT/data" "$OUT/results"
echo "results: $OUT/results"
