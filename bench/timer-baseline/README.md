# Four ways to schedule a beat in the browser

Where in the audio stream does each click land, and how far is that from where it
should be? We compared four ways to write a browser metronome.

| | Method | File |
|---|---|---|
| A | Plain timer: `setInterval(click, 60000 / bpm)`, sound starts in the callback | `pages/a-interval.html` |
| B | Self-correcting timer: `setTimeout`, each delay computed as ideal time minus now, sound starts in the callback | `pages/b-self-correcting.html` |
| C | Lookahead: a timer wakes every 25 ms and hands the beats of the next 100 ms to the Web Audio clock with `osc.start(time)` | `pages/c-lookahead.html` |
| D | Counting samples in an AudioWorklet: this engine | the online metronome for the archived runs, `examples/web` for new runs |

We wrote A, B and C as minimal versions of each method for this comparison. They are
not taken from any product. You can open the three pages in a browser and listen.

> **Newer and stricter:** [v2](./v2) repeats the comparison with the same sample rate, click
> and detection for all four methods, and measures D in the background as well. Use its
> numbers when you compare the methods. This page describes the older records.

## Read this first: what the archive is and is not

`data/` holds 59 records from 2026-12-22, exactly as they were written. Treat them as
case data from one computer and one browser, not as a controlled comparison:

- **Sample rate.** A, B and C ran at 48,000 Hz. D ran at 44,100 Hz, because the page
  asks for that rate. One sample is about 0.021 ms and 0.023 ms.
- **Click sound.** A, B and C play 30 ms of a 1000 Hz sine. D plays the regular click
  of this engine, which is 20 ms long and decays.
- **Detection.** A click counts as new after a quiet gap: 5 ms for A, B and C, 100 ms
  for D.
- **C's settings.** C looks 100 ms ahead and its clicks last 30 ms. In the busy scene the
  main thread stalls for 80-150 ms, so some stalls are longer than the lookahead. The
  lost clicks reported below belong to this combination. They do not show that every
  scheduler that works ahead loses clicks.
- **Background.** D was not measured in a background tab, so nothing here says how this
  engine behaves there.
- **Load.** Six browsers ran at a time, and other work was running on the machine. The
  load at the end of each run is in the `load1` column.
- The page used for D was the website build of 2026-12-21, not the example in this
  repository. It loaded the same `metronome.wasm` that `wasm/build.sh` produces (see
  [wasm](../../wasm)).

Results also depend on the lookahead chosen for C and on how busy the page is.

## How it was measured

- **The position in the audio stream, not the time of the callback.** `tap.js` is
  injected before the page's own scripts. It routes everything sent to
  `ctx.destination` through a bus with an AudioWorklet that finds the start of every
  click: the first sample above 0.001 after a quiet gap. It records frame numbers.
- **Ideal positions** count from the first click in the window: first click +
  k x sample rate x 60 / bpm. The delay between pressing start and the first sound is
  not measured.
- Each run uses a fresh Chromium with its own profile and no network. Counting starts
  2 seconds after start, or 15 seconds after switching away in the background scenes.
  Each run lasts 5 minutes, and each combination was run twice.
- Chromium is controlled directly over its debugging protocol. Playwright turns
  background throttling off, so it cannot be used for the background scenes.

| Scene | What happens |
|---|---|
| `idle` | page in the foreground, nothing else going on |
| `busy` | foreground; the main thread spins for 80-150 ms, waits 1 second, and repeats (fixed seed; the same sequence for all four methods) |
| `bg-audible` | another tab is in front, and the browser considers this tab to be playing audio |
| `bg-throttled` | another tab is in front, and the browser considers this tab silent, so it throttles timers |

Two background scenes are needed because Chromium throttles only tabs that are not
playing audio. With `--mute-audio` every tab counts as silent, which is not what
happens to a metronome you can hear. `bg-audible` uses the real audio device. The
clicks are multiplied by 0, and an inaudible signal with the same rhythm makes the
browser treat the tab as playing. `audible-ext/` is a small extension that only
reads that state.

## Results of the archived runs

MacBook Pro with Apple M3 Pro, macOS 26.6.2, Chromium 130.0.6723.31, headless. Both
runs of each combination are side by side in `results/summary.md`; every single run is
in `results/runs.tsv`.

1. **Idle foreground.** For A and B the intervals have a standard deviation of about
   1.7 to 2.4 ms, and the maximum beat-interval error (the largest difference between
   the gap from one click to the next and the ideal gap) is 4 to 6.7 ms. For C and D it
   is about 0.015 ms, which is less than one sample.
2. **A runs fast at 97 BPM.** After 5 minutes it is about 272 ms early. That is the
   accumulated offset, not the error of one interval. `setInterval` as used here works in
   whole milliseconds, so 60000 / 97 = 618.557 ms becomes 618 ms. At 120 BPM
   a beat is exactly 500 ms and there is no such drift. B corrects itself on every beat
   and does not drift at either tempo.
3. **Busy main thread.** For A and B, 15 to 19% of the intervals are off by more than
   20 ms, and the largest deviation (128 to 149 ms) is about as long as the longest
   stall. C loses 1 to 3 clicks in 5 minutes and plays a few others late; the rest are
   on time. D does not change.
4. **Why C loses clicks.** It schedules at most 100 ms ahead. After a longer stall some
   beats are already in the past. `osc.start(past time)` plays at once, but these
   clicks last 30 ms: if the beat is more than 30 ms late, the stop time has passed as
   well and nothing sounds. A longer sound would be late instead of missing. We expect
   that a lookahead longer than the longest stall would avoid this, but did not test
   it.
5. **Background tab that is playing audio.** A, B and C behave as in the foreground.
6. **Background tab that is throttled.** A and B click about once per second at first. In
   these records that stage ends about 45 seconds into the measurement, and the last
   clicks of each run are about one minute apart. We detected 49 or 50 clicks per run
   (about 600 expected at 120 BPM, 485 at 97 BPM). For C we detected none at 120 BPM and
   9 or 10 at 97 BPM. This applies only when the browser considers the tab silent; compare point 5.

## Limits

- One computer and one version of Chromium. No Safari, Firefox, Windows or phones.
- The busy scene is artificial and heavy. Its percentages say nothing about ordinary
  web pages.
- The measurement ends where the page hands its samples to the browser. It does not
  include the sound card, Bluetooth, or an audio thread that cannot keep up. "D does
  not change" refers to a busy main thread; a stalled audio thread was not tested.

## Run it again

```sh
wasm/build.sh                                             # D needs it; run.sh stops without it
bench/timer-baseline/run.sh                               # about 55 minutes, silent
SECONDS_EACH=20 REPS=1 bench/timer-baseline/run.sh        # a quick try
```

Requires Node 22+, Python 3 and a Chromium (`npx playwright install chromium`, or set
`CHROME`). Every run creates its own directory, `out/run-<date>-<time>-<process id>/`,
with the records in `data/` and the tables in `results/`, and prints its path. With
`OUT=<directory>` it is created there instead. Nothing that already exists is overwritten
or deleted, and that includes the archive. In new runs D is the page in `examples/web`,
so the differences in sample rate, sound and detection listed above remain.

To recompute the tables from the archive:

```sh
mkdir -p /tmp/t && python3 bench/timer-baseline/analyze.py bench/timer-baseline/data /tmp/t
diff /tmp/t/runs.tsv bench/timer-baseline/results/runs.tsv
```

## Columns of `results/runs.tsv`

| Column | Meaning |
|---|---|
| `clock` | `muted`: `--mute-audio`, no audio device; `device`: clock of the real device, still silent |
| `beats`, `expected` | clicks detected in the window; clicks there should be, counted from the first one |
| `mean_dev_ms`, `sd_ms` | interval minus nominal interval: mean and standard deviation |
| `max_abs_dev_ms`, `min_dev_ms`, `max_dev_ms` | the same: largest absolute value, smallest, largest |
| `missing` | `expected` minus `beats` |
| `drift_end_ms` | last click against first click + (number of clicks - 1) beats; negative = early. A lost click counts as late |
| `grid_end_ms`, `grid_max_abs_ms`, `grid_gt5` | distance to the **nearest** ideal beat: last click, largest, number above 5 ms. Lost clicks do not count as late. Not meaningful once the drift exceeds half a beat |
| `pos_min_ms`, `pos_max_ms` | earliest and latest click, on the same basis as `drift_end_ms` |
| `pct_gt5`, `pct_gt10`, `pct_gt20` | percentage of intervals off by more than 5 / 10 / 20 ms |
| `late_calls`, `late_calls_gt30ms`, `late_max_ms` | C only: beats already past when scheduled, those at least 30 ms past, and the latest |
| `jank_n`, `jank_mean_ms`, `jank_max_ms` | stalls produced: number, mean, longest |
| `tab_audible` | whether the browser considered the tab audible (background scenes) |
| `load1` | 1-minute load average at the end of the run |

License: scripts Apache-2.0; `data/` and `results/` CC BY 4.0 (see the
[bench README](../README.md)).
