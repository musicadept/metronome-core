#!/bin/bash
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# Runs the whole comparison one run at a time, then the statistics. About 7 hours, silent.
#
#   CHROME=<executable> OUT=<directory> bench/timer-baseline/v2/run.sh
#
# OUT must be a new directory, or that of an interrupted run: records that exist are kept and skipped.
# Nothing in it is ever deleted or overwritten. SECONDS_EACH=20 REPS=1 is a quick try-out.
# Order: repetition by repetition through all cells; the four methods of a cell follow each other, and each repetition
# starts with a different method. Cells whose runs differ a lot (rule in analyze.py) then get two more runs.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
: "${CHROME:?set CHROME to the Chrome or Chromium executable}" "${OUT:?set OUT to the directory for this run}"
export CHROME
S="${SECONDS_EACH:-300}"; REPS="${REPS:-3}"
mkdir -p "$OUT/data" "$OUT/results"
KEEP=(); command -v caffeinate >/dev/null && KEEP=(caffeinate -i -s)
one() { # one <impl> <bpm> <scene> <rep> [marker]
  local name="$1-$2-$3-r$4"; [ "${5:-on}" = on ] || name="$1-$2-$3-silent-tab-r$4"
  [ -e "$OUT/data/$name.json" ] && return
  ${KEEP[@]+"${KEEP[@]}"} node "$HERE/drive.mjs" --impl "$1" --bpm "$2" --scene "$3" --rep "$4" --marker "${5:-on}" --seconds "$S" --out "$OUT/data/$name.json" 2>&1 | tee -a "$OUT/log.txt"
}
[ -e "$OUT/results/environment.json" ] || node "$HERE/environment.mjs" "$OUT/results/environment.json" || exit 1
order=(A B C D)
for ((rep = 1; rep <= REPS; rep++)); do
  for bpm in 97 120; do for scene in idle busy background; do for i in 0 1 2 3; do
    one "${order[(i + rep - 1) % 4]}" "$bpm" "$scene" "$rep"
  done; done; done
done
python3 "$HERE/analyze.py" --spread "$OUT/data" | tee "$OUT/spread.txt"
while read -r impl bpm scene; do
  for rep in $((REPS + 1)) $((REPS + 2)); do one "$impl" "$bpm" "$scene" "$rep" < /dev/null; done
done < <(grep -E '^[ABCD] ' "$OUT/spread.txt")
# Additional runs. C with a scheduled stop(): shows when a late click is lost instead of late.
# A in a tab that the browser considers silent: shows that the background tab of this setup really is in the background.
for ((rep = 1; rep <= REPS; rep++)); do for bpm in 97 120; do one Cstop "$bpm" busy "$rep"; done; done
one A 120 background 1 off
python3 "$HERE/analyze.py" "$OUT/data" "$OUT/results"
grep FAILED "$OUT/log.txt" && echo "some runs failed (see log.txt); run the same command again to repeat them"
echo "done: $OUT"
