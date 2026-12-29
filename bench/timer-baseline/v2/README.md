# Four ways to schedule a beat in the browser, under identical conditions

Where in the audio stream does each click land, and how far is that from where it should
be? This is a controlled rerun of the [older comparison](../README.md). There, D ran at a
different sample rate, with a different click and a different detection gap than A, B and C,
and was not measured in the background. Here everything except the scheduling method is
the same. The older records are kept unchanged; the two sets should not be mixed.

| | Method | File |
|---|---|---|
| A | Plain timer: `setInterval(click, 60000 / bpm)`, sound starts in the callback | `pages/a-interval.html` |
| B | Self-correcting timer: `setTimeout`, each delay computed as ideal time minus now, sound starts in the callback | `pages/b-self-correcting.html` |
| C | Lookahead: a timer wakes every 25 ms and hands the beats of the next 100 ms to the Web Audio clock with `start(time)` | `pages/c-lookahead.html` |
| D | Counting samples in an AudioWorklet: this engine, unmodified `worklet.js` and `metronome.wasm` | `pages/d-engine.html` |

We wrote A, B and C as minimal versions of each method. They are not taken from any
product. D is our own engine, so check the method and the raw data rather than trust us:
every record is in `data/`.

## Results, 2026-12-29

One computer (MacBook Pro, Apple M3 Pro, macOS 26.6.2) and one browser (Chrome
159.0.8154.113). Range over all runs of a cell. Every run lasts five minutes: 485 beats at
97 BPM, 600 at 120 BPM. Values of each single run: `results/summary.md` and, with more
columns, `results/runs.tsv`.

| method | BPM | scene | runs | expected beats | detected | missing | max interval error ms | drift at the end ms | beats off by more than 10 ms |
|---|---|---|---|---|---|---|---|---|---|
| A | 97 | idle | 3 | 485 | 485 | 0 | 5.44 | -267 | 95.1 to 95.5% |
| B | 97 | idle | 3 | 485 | 485 | 0 | 5.44 | -0.11 | 0% |
| C | 97 | idle | 3 | 485 | 485 | 0 | 0.015 | 0.015 | 0% |
| D | 97 | idle | 3 | 485 | 485 | 0 | 0.015 | 0.015 | 0% |
| A | 97 | busy | 3 | 485 | 485 | 0 | 133 to 149 | -272 to -267 | 95.3 to 96.7% |
| B | 97 | busy | 3 | 485 | 485 | 0 | 128 to 139 | -0.11 | 8.45 to 10.3% |
| C | 97 | busy | 5 | 485 | 485 | 0 | 33.1 to 48.5 | 0.015 | 0.62 to 1.65% |
| D | 97 | busy | 3 | 485 | 485 | 0 | 0.015 | 0.015 | 0% |
| A | 97 | background | 3 | 485 | 485 | 0 | 5.44 | -272 to -267 | 95.1 to 95.5% |
| B | 97 | background | 3 | 485 | 485 | 0 | 5.44 | -0.11 to 5.22 | 0% |
| C | 97 | background | 3 | 485 | 485 | 0 | 0.015 | -0.006 | 0% |
| D | 97 | background | 3 | 485 | 485 | 0 | 0.015 | -0.006 | 0% |
| A | 120 | idle | 3 | 600 | 600 | 0 | 4.00 to 6.67 | -1.33 to 4.00 | 0% |
| B | 120 | idle | 3 | 600 | 600 | 0 | 4.00 to 6.67 | -1.33 | 0% |
| C | 120 | idle | 3 | 600 | 600 | 0 | 0 | 0 | 0% |
| D | 120 | idle | 3 | 600 | 600 | 0 | 0 | 0 | 0% |
| A | 120 | busy | 3 | 600 | 600 | 0 | 124 to 143 | -1.33 to 4.00 | 9.00 to 10.0% |
| B | 120 | busy | 5 | 600 | 600 | 0 | 127 to 148 | -1.33 to 41.3 | 8.67 to 9.67% |
| C | 120 | busy | 3 | 600 | 600 | 0 | 28.7 to 44.7 | 0 | 0.50 to 1.33% |
| D | 120 | busy | 3 | 600 | 600 | 0 | 0 | 0 | 0% |
| A | 120 | background | 3 | 600 | 600 | 0 | 6.67 | -1.33 | 0% |
| B | 120 | background | 3 | 600 | 600 | 0 | 6.67 | -1.33 | 0% |
| C | 120 | background | 3 | 600 | 600 | 0 | 0 | 0 | 0% |
| D | 120 | background | 3 | 600 | 600 | 0 | 0 | 0 | 0% |

- **No method lost a beat** in these 24 cells. They differ in when the beats sound.
- **A is about 270 ms early after five minutes at 97 BPM**, in every scene.
  60000 / 97 = 618.557 ms, but the clicks come 618 ms apart on average. At 120 BPM a beat
  is exactly 500 ms and nothing accumulates. For this reason nearly all beats of A at
  97 BPM are more than 10 ms off, although single intervals are at most 5.4 ms off when the
  page is idle.
- **A and B follow the main thread.** With a busy main thread the largest interval error is
  124 to 149 ms, about the length of the longest stall. B returns to the grid afterwards.
- **C is as exact as D unless a stall outlasts its lookahead.** Then the beat sounds late, by
  up to 48.5 ms here, and the next one is on time again.
- **D did not change in any scene.** It is not perfect: at 97 BPM a beat falls between two
  samples, so its beats are up to 0.018 ms off, less than one sample (0.021 ms). C has the
  same error when idle.
- **Background tab.** While the browser considers the tab to be playing audio, all four
  behave as in the foreground.

### Late or lost?

In the older comparison C lost 1 to 3 clicks per run with a busy main thread. That came
from how its click was made: an oscillator with a scheduled end. If both the start and
the end are already past, nothing sounds. Here C plays a buffer and has no scheduled end,
so a late click is late, not lost. To confirm this we ran C with a scheduled end as well
(`c-lookahead.html?stop=1`, `Cstop` in the tables): it lost 1 to 4 clicks per run,
and other late clicks were cut short (`clicks_cut_short`).

## Conditions, the same for all four methods

- 48,000 Hz, requested explicitly; `latencyHint: 'interactive'`.
- One click: 30 ms of a 1000 Hz sine, peak 0.5, computed by `pages/click.js`. D gets the
  same samples as its sound.
- One detector (`tap.js`), injected before the page's scripts: everything sent to
  `ctx.destination` first passes an AudioWorklet that records the frame of the first sample
  above 0.001 after at least 20 ms of quiet.
- The real audio device in every scene. The clicks are multiplied by 0 on the way to it, so
  the runs are silent.
- An inaudible signal (one smooth 30 ms bump per beat, -54 dBFS) goes to the device in every
  scene. Without it Chrome would consider the tab silent and slow down its timers in the
  background, which does not happen to a metronome you can hear.
- One run at a time, each in a fresh headless Chrome with an empty profile and no network.
  Order: the four methods of a cell follow each other, and each repetition starts with a
  different method.

| Scene | What happens |
|---|---|
| `idle` | page in the foreground, nothing else going on |
| `busy` | foreground; the main thread spins for 80 to 150 ms, waits 1 second, and repeats. The spin lengths come from a fixed seed (1000 x repetition + BPM), so all methods get the same sequence. About 270 stalls per run |
| `background` | another tab is in front; counting starts 15 seconds after switching |

All parameters are in `config.mjs`. `results/environment.json` records them together with
the machine, the versions and the SHA-256 of every script and of the engine files.

## How the numbers are computed

`analyze.py` does not distinguish between the methods.

- **Ideal position** of beat k: first click in the window + k x sample rate x 60 / bpm.
  So the delay between pressing start and the first sound is not measured, and the error
  of the first click is contained in all others (up to about 5 ms for A and B).
- **Missing beats**: gaps of about two or more beats between neighboring clicks, and beats absent at the end.
- **Maximum interval error**: largest difference between the distance of two neighboring
  clicks and the ideal distance.
- **Drift at the end**: deviation of the last beat from its ideal position; negative = early.
  If a stall happens to hit the last beat, that shows up here (B, 120 BPM, busy, run 2).
- **Beats off by more than 10 ms**: share of beats further than that from their ideal position.
- `results/beat-deviation.csv` has the deviation of every beat for one run per cell: the
  median run by root mean square deviation.

**The reference is the audio clock.** C and D schedule on that clock, A and B on the
system clock. If the two ran apart, only A and B would show it. They did not: the
difference between the clocks (`audio_clock_ppm`) stayed below 1 part per million, 0.3 ms
in five minutes, in all runs of the comparison.

## Irregularities

Nothing was left out. The rule for repeating a cell was fixed before the first run
(`differs` in `analyze.py`).

- **B, 120 BPM, busy** exceeded the limit for the spread of the drift, because a stall hit
  the last beat of run 2. It got two more runs, as the rule says.
- **C, 97 BPM, busy, run 3**: the display of the computer went to sleep 14 seconds into the
  run, and Chrome reported the page as hidden from then on. The tab still counted as
  playing audio and the stalls continued, but strictly speaking this is not a foreground
  run. Its largest interval error (48.5 ms) is
  close to that of run 5 (48.1 ms), when the page was visible throughout. We kept it and added two more runs; this was
  decided after the fact.
- **The display was asleep during part of the other runs** as well (04:52 to 06:48 and
  07:20 to 09:24 UTC; compare `started_at`). Those pages reported the expected visibility
  throughout, and we see no difference between the runs with and without display.
- **Interrupted clicks, mostly in A and B.** About 0.6% of the clicks of A and B contain one or two silent
  blocks of 128 samples (`clicks_interrupted`; 1567 or 1695 samples from start to end instead of 1439). We do not know why.
  It affects how these clicks sound, not where their start was detected. C has a single one in
  all its runs, D none.
- `tab_audible` was sometimes `false` for a moment at 97 BPM, for all methods. No timers were
  slowed down.
- **Control**: A in a background tab without the inaudible signal got 49 of 600 clicks out.
  So the background tab of this setup really is treated as one.

## Limits

- One computer, one version of Chrome, headless. No Safari, Firefox, Windows or phones.
- The busy scene is artificial and heavy. Its numbers say nothing about ordinary web pages,
  and C's depend on the lookahead: we expect that one longer than the longest stall would
  avoid the late beats, but did not test it.
- The measurement ends where the page hands its samples to the browser. The sound card,
  Bluetooth and dropouts of the audio thread are not included. D depends on the audio
  thread; a stalled audio thread was not tested. Chrome reported no underruns.

## Run it again

```sh
wasm/build.sh         # D needs wasm/metronome.wasm
CHROME=<Chrome executable> OUT=<new directory> bench/timer-baseline/v2/run.sh     # about 7 hours, silent
```

Requires Node 22+ and Python 3. `SECONDS_EACH=20 REPS=1` is a quick try-out. An interrupted
run continues when started again with the same `OUT`. To recompute the tables from the
published records:

```sh
mkdir -p /tmp/t && python3 bench/timer-baseline/v2/analyze.py bench/timer-baseline/v2/data /tmp/t
diff -r -x environment.json /tmp/t bench/timer-baseline/v2/results
```

License: scripts Apache-2.0; `data/` and `results/` CC BY 4.0 (see the
[bench README](../../README.md)).
