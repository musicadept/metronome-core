# Speaker to microphone

The offline test checks numbers in a buffer. This one checks sound in a room: a
browser plays the metronome through the speakers of a computer, a microphone
records it, and a script measures the spacing of the clicks.

## What is kept from our recordings

We made two recordings on 2026-12-21. **The full recordings and the per-click tables
were not kept.** What remains, and what you find here:

- the scripts: `drive.mjs` (plays), `rec.py` (records), `analyze_recording.py`
  (measures);
- the summaries written by the analysis: `results/rec97.json` and
  `results/rec120.json`;
- the self-test of the analysis on simulated recordings: `selftest.sh` and
  `results/recording-selftest.json`.

You can repeat the method on your own machine, but you cannot re-analyze our
recordings.

## Setup

| | |
|---|---|
| Computer | MacBook Pro (Mac15,6, Apple M3 Pro), macOS 26.6.2 |
| Browser | Chromium 130.0.6723.31 with a visible window, page in the foreground |
| Page | the online metronome: first-beat accent off, no subdivision, 4/4 |
| Playback | built-in speakers; the page ran at 44,100 Hz, the device at 48,000 Hz |
| Recording | built-in microphone, mono, 44,100 Hz, 24-bit |
| Load | nothing else demanding was running |

The microphone and the speakers sit in the same case, a few centimeters apart.

## Results

| | 97 BPM, about 15 min | 120 BPM, about 5 min |
|---|---|---|
| Clicks detected | 1,457 | 602 |
| Gaps between the first and the last detected click | none | none |
| Intervals against their mean: standard deviation | 0.0108 ms | 0.0001 ms |
| Intervals against their mean: largest deviation | about 0.015 ms | about 0.0002 ms |
| Clicks against a fitted line: standard deviation | 0.0065 ms | 0.0001 ms |
| Intervals off by more than 0.5 ms | 0 | 0 |

At 97 BPM a beat is not a whole number of samples, so the engine rounds. That rounding
alone gives a standard deviation of 0.0065 ms around the fitted line (case A of the
self-test, which skips speakers and microphone). The recording shows the same value.
At 120 BPM a beat is exactly 22,050 samples and there is nothing to round.

## What this does not show

- **Tempo accuracy against real time.** The speakers and the microphone may share a
  clock, in which case a clock error cancels out. Use a separate recorder for that.
- **Whether every beat since pressing start was heard.** The number of beats is
  inferred from the first and the last detected click. The counter on the page showed
  1,458 and 604, slightly more than we detected. We did not find out why.
- Latency between pressing start and the first sound, or between sound and screen.
- Any other computer, browser, phone, Bluetooth device, or a busy machine.

## Run it again

```sh
pip3 install numpy sounddevice
npm install playwright-core && npx playwright install chromium
wasm/build.sh
python3 -m http.server 8000 --bind 127.0.0.1 &     # in the root of the repository
bench/recording/run.sh 97 900                      # plays out loud for 15 minutes
```

Every run creates its own directory, `bench/recording/out/run-<date>-<time>-<process id>/`,
for the recording, the logs and the results. With `REC_DIR=<directory>` it is created
there instead. Existing files are never overwritten. This plays `examples/web`, not the
website.

Playback starts once the microphone delivers sound. If the microphone cannot be opened or
delivers only silence, if the page does not play, or if you press Ctrl-C, the script stops
the recorder and the browser and returns an error. What was recorded until then is kept but
not analyzed.

Check these first:

- A visible window is needed. A headless browser shows the page as playing but sends
  nothing to the speakers.
- Make sure your recorder does not drop audio. On our machine, recording with
  FFmpeg's AVFoundation input lost about 8% of the samples, which looked like jitter
  of 16 ms. `rec.py` logs overflows and gaps in the device time.
- Turn the accent and subdivisions off, so that every click sounds the same.

To analyze a recording from any other device:

```sh
python3 bench/recording/analyze_recording.py recording.wav --bpm 97 --csv clicks.csv
```

## How good is the analysis?

`selftest.sh` renders clicks with the engine, turns them into simulated recordings and
compares the result with the known positions.

| Case | Simulated | Detection error |
|---|---|---|
| A | direct output, 97 BPM, 20 min | below 0.0000001 samples |
| B | resampled to 48 kHz, clock 80 ppm off, noise and hum, 97 BPM, 60 min | standard deviation 0.8 µs, largest 2.7 µs; reported 80.0 ppm |
| C | clock 150 ppm off, noise, 3 clicks removed, one 5 ms jump, 133 BPM, 10 min | standard deviation 0.9 µs, largest 2.7 µs; found the 3 missing clicks and the jump |

A real room adds reflections and noise, so expect larger errors there.

License: scripts Apache-2.0; `results/` CC BY 4.0 (see the [bench README](../README.md)).
