# Benchmarks

Three separate tests. Each answers a different question, and none replaces another.

| | Question | Measured in | Not covered |
|---|---|---|---|
| [offline](./offline) | On which sample does the engine place each beat, and does the error grow over hours? Do the native and the WebAssembly build agree? | the generated samples | speaker latency, Bluetooth, dropouts during playback, clock error of a device |
| [timer-baseline](./timer-baseline) | How far off are four common ways to schedule beats in a browser? | the audio stream of real Chromium pages | other browsers and devices; anything after the browser |
| [recording](./recording) | Are the beats still even after a speaker, a room and a microphone? | a recording on one computer | tempo against real time, latency, other devices |

## Offline test

### What is tested

60 setups: 2 sample rates (44,100 and 48,000 Hz) x 10 tempos (30, 60, 71, 97, 120,
133, 157, 200, 233, 300 BPM) x 3 subdivisions (none, triplets, sixteenths), in 4/4
without a first-beat accent. For each setup the engine generates eight hours of audio
offline, once as a native build and once as WebAssembly. Three setups are also run for
24 hours, native only: 44,100 Hz / 97 BPM, 48,000 Hz / 133 BPM, and 44,100 Hz /
233 BPM with sixteenths.

The sounds are single-sample impulses, so every non-zero output frame is the start of
a click and finding it involves no estimate. The native build renders blocks of random
size between 1 and 4,096 frames. The WebAssembly build runs in Node through
`examples/web/worklet.js` with a simulated AudioWorklet, 128 frames at a time. No
browser and no sound card are involved.

Ideal positions: beat k belongs at k x sample rate x 60 / bpm, and click j, counting
subdivisions, at j x sample rate x 60 / (bpm x clicks per beat).

### Results, 8 hours per setup

| | |
|---|---|
| Beats, per build | 4,034,892 |
| Largest deviation of a beat from its ideal position | 1 sample (0.023 ms at 44.1 kHz) |
| Clicks including subdivisions, per build | 10,759,692 |
| Largest deviation of a click, subdivisions included | about 1.293 samples (0.027 ms; 48,000 Hz, 157 BPM, triplets) |
| Setups in which native and WebAssembly have the same frame numbers | 60 of 60 |

- **The error does not grow.** The three 24-hour runs have the same largest deviations
  as the same setups after 8 hours.
- **Beats are early, never late**, by 0 to 1 sample. The engine rounds each beat down
  and carries the fraction over. Where a beat should fall exactly on a sample, the
  floating-point sum is sometimes a hair below the whole number, and the beat lands
  one full sample early.
- **Subdivisions can be off by more than one sample** because they are placed inside a
  beat whose own start and length are already rounded, and are then rounded again.
- When a beat is a whole number of samples (30, 60, 120, 200 and 300 BPM here), every
  beat is exactly on its ideal position.

[How it works](../docs/how-it-works.md) explains the rounding in detail.

### Run it

```sh
wasm/build.sh                       # needs Emscripten
bench/offline/run.sh                # 8-hour and 24-hour runs
HOURS=0.05 bench/offline/run.sh     # 3 minutes per setup, a quick check
```

Requires a C++17 compiler, Node 18+ and Python 3 (standard library only). `CXX` selects
the compiler and `JOBS` the number of parallel runs. On an Apple M3 Pro with 12
parallel runs the full test took about three minutes.

Every run creates its own directory, `bench/offline/out/run-<date>-<time>-<process id>/`,
and prints its path at the end. With `OUT=<directory>` it is created there instead.
Nothing that already exists is overwritten or deleted. A full run takes about 290 MB;
delete old ones by hand.

`run.sh` ends with `verify.py`, which recomputes the deviations from the recorded
frame numbers and fails if

- a setup, a beat or a click is missing;
- a beat is more than 1 sample off, or any click more than 1.3 samples;
- the two builds differ in a single frame number;
- in the full run, the result tables or the checksums differ from the published ones.

### Files

| | |
|---|---|
| `offline/results/native-8h.tsv`, `wasm-8h.tsv`, `native-24h-spot.tsv` | one line per setup |
| `offline/results/SHA256SUMS`, `archive.sha256` | checksums of the frame lists and of the archive that holds them |
| `offline/metronome_bench.cpp`, `wasm_bench.mjs` | the recorders |
| `offline/analyze.py` | statistics, writes the tables |
| `offline/verify.py` | the checks listed above |
| `offline/pack.py` | packs the frame lists of a full run: `python3 bench/offline/pack.py <run directory> <archive.tar.xz> <SHA256SUMS>` |

The frame number of every beat and click is about 255 MB of raw data. It is not in the
repository but attached to the release as `metronome-core-beat-frames.tar.xz`.

Columns of the tables: `beat_*` covers beats only, `click_*` covers beats and
subdivisions together. `*_interval_*` compares neighboring clicks with the ideal
interval; `*_pos_err_*` compares positions with the ideal grid (negative = early);
`*_final_drift_*` is the deviation of the last click. `render_seconds` is the time the
machine took and is the only column that changes between runs.

The frame lists and their checksums come from a run on 2026-12-28 that gave the same
tables. The published tables were made on 2026-12-21 on a MacBook Pro (Apple M3 Pro, macOS
26.6.2, Apple clang 21, Node 22).

## License

The scripts are covered by Apache-2.0, like the rest of the code.

The data, result tables and charts in this directory and the released frame lists are
licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). You may use
them for any purpose, including commercially, if you give credit and link to the
license:

> Data: [MusicAdept](https://www.musicadept.com/), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)

If you changed the data, say what you changed, for example by adding "converted to
milliseconds" or "only the 97 BPM runs".
