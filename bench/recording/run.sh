#!/bin/bash
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# run.sh <bpm> <seconds>   Plays the metronome through the speakers and records it with the default microphone.
#
#   REC_DIR=...   where to create the run directory (default: bench/recording/out)
#   PYTHON=...    a Python with numpy and sounddevice (default: python3)
#   PLAYWRIGHT=, CHROME=, PAGE_URL=   see drive.mjs
#
# Every run writes to a new directory, $REC_DIR/run-<date>-<time>-<process id>. Playback starts once the microphone delivers
# sound. If the recorder or the player fails, or the script is interrupted, both are stopped and the exit status is not 0.
set -eu
[ $# -eq 2 ] || { echo "usage: run.sh <bpm> <seconds>" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
PARENT=${REC_DIR:-$HERE/out}
PYTHON=${PYTHON:-python3}
"$PYTHON" -c 'import numpy, sounddevice' || { echo "needs numpy and sounddevice: pip3 install numpy sounddevice" >&2; exit 1; }
mkdir -p "$PARENT"
DIR=$(cd "$PARENT" && pwd)/run-$(date +%Y%m%d-%H%M%S)-$$
mkdir "$DIR" # fails if it exists
echo "run directory: $DIR"

recorder=
player=
stop() { # stop <process id>: asks it to end, waits up to 5 seconds, then forces it
  [ -n "$1" ] || return 0
  kill "$1" 2>/dev/null || true
  for _ in $(seq 50); do kill -0 "$1" 2>/dev/null || break; sleep 0.1; done
  kill -KILL "$1" 2>/dev/null || true
  wait "$1" 2>/dev/null || true
}
trap 'trap "" INT TERM HUP; stop "$player"; stop "$recorder"' EXIT
trap 'echo "interrupted" >&2; exit 130' INT
trap 'echo "interrupted" >&2; exit 143' TERM
trap 'exit 129' HUP
recorder_failed() {
  wait "$recorder" && return 1
  recorder=
  echo "recording failed:" >&2; tail -n 3 "$DIR/rec$1.log" >&2
}

"$PYTHON" "$HERE/rec.py" "$DIR/rec$1.wav" $(( $2 + 12 )) > "$DIR/rec$1.log" 2>&1 &
recorder=$!
waited=0
until grep -q '^ready' "$DIR/rec$1.log"; do # rec.py gives up by itself if no sound arrives; the limit is for a hanging audio system
  if ! kill -0 "$recorder" 2>/dev/null; then recorder_failed "$1" || echo "the recorder ended early" >&2; exit 1; fi
  waited=$((waited + 1))
  [ "$waited" -le 300 ] || { echo "the microphone did not open within a minute" >&2; exit 1; }
  sleep 0.2
done

node "$HERE/drive.mjs" "$1" "$2" 0 "$DIR/drive$1.log" &
player=$!
while kill -0 "$player" 2>/dev/null; do
  if [ -n "$recorder" ] && ! kill -0 "$recorder" 2>/dev/null; then
    if recorder_failed "$1"; then exit 1; fi
    recorder= # ended on schedule, just before the player
  fi
  sleep 0.2
done
status=0
wait "$player" || status=$?
player=
[ "$status" = 0 ] || { echo "playback failed, not analyzed; see $DIR/drive$1.log" >&2; exit 1; }
if [ -n "$recorder" ]; then
  while kill -0 "$recorder" 2>/dev/null; do sleep 0.2; done
  if recorder_failed "$1"; then exit 1; fi
  recorder=
fi
"$PYTHON" "$HERE/analyze_recording.py" "$DIR/rec$1.wav" --bpm "$1" --csv "$DIR/rec$1.csv" --json "$DIR/rec$1.json"
echo "results: $DIR/rec$1.json"
