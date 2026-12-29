# MusicAdept Metronome Core

We are MusicAdept, a team that builds tools for musicians. The MusicAdept app
has a metronome, a tuner, ear training and a sheet music library.

This repository is the engine behind our metronome: a beat scheduling and
mixing engine we designed and wrote ourselves, which places every beat to
within a single audio sample, about 0.02 ms. The MusicAdept metronome on iOS,
Android, HarmonyOS and the web all run this same code.

**[Online metronome: open it and play](https://www.musicadept.com/en/tools/metronome/)** ·
**[Get the MusicAdept app](https://www.musicadept.com/en/download/)** ·
[简体中文](./README.zh-CN.md)

For developers: [Quick start](#quick-start) · [Measured results](#measured-results) · [Reproduce the benchmarks](./bench)

## Why we built our own engine

A metronome looks like the simplest program there is: make a sound at a fixed
interval. The obvious way to write one is to start a timer and play a sound
each time it fires.

We did not build ours that way, because a timer cannot give a metronome the
accuracy it needs. A timer only promises to call you no earlier than the time
you asked for. How much later depends on how busy the system is. In a
metronome, that shows up as the following problems.

**It drifts.** The timer most web pages use only takes whole milliseconds.
At 97 BPM a beat is 618.557 ms, so the timer runs at 618 and every beat comes a little over half
a millisecond early. We measured this in a browser: after five minutes the
click was about 270 ms early, close to half a beat. At 120 BPM a beat is exactly
500 ms and the problem disappears. A metronome like this is right at some
tempos and wrong at others, and the player has little chance of noticing.

**When the interface is busy, the beat is late.** Timers share a thread with
the interface. While a page lays out or scrolls, or an app refreshes a list
or collects garbage, the timer waits in line. We measured it with a simulated
busy interface: about one beat in five was off by more than 10 ms, and the
worst was off by 130 to 150 ms.

**In the background, the system stops guaranteeing timers.** Browsers
throttle timers in background tabs they consider silent. Phones merge and
delay timers to save power, and may suspend them entirely. Whether the
metronome keeps time, or keeps sounding at all, then depends on what the
system decides at that moment, not on the program.

**When the timer fires, the sound still does not start at once.** The timer
only asks for a sound to be played. Between that request and the speaker
moving there is player start-up and system buffering, and that delay is not
the same each time.

**Sounds get in each other's way.** If each beat is a separate playback, the
tail of one click is still ringing when the next one starts. Either the tail
is cut off, or the sounds pile up and distort. Fast tempos and subdivisions
make this obvious.

We also measured the two usual improvements. A timer that checks the clock
and corrects itself no longer drifts, but each beat still shakes with the
interface. Scheduling the next few beats ahead of time is very accurate while
the machine is idle, but when the interface stalls and the scheduler cannot
keep up, beats arrive late: by up to about 48 ms under our test conditions.
If the code also schedules the end of each click, a beat that is late enough
makes no sound at all.

For someone practising, these are not small flaws. A metronome is the ruler
you measure your own time against. If the ruler speeds up and slows down,
you learn to do the same.

## How we do it

We build tools for musicians, and of all those tools the metronome is the one
that has to be right. It is the reference a player calibrates against. Our
standard for it is that it should hold up under a professional player and in
a recording session.

So we set timers aside and designed this engine from scratch. It takes time
the way professional recording software does: the only clock is the count of
audio samples. This is known as sample-accurate scheduling.

The engine has one rule: **time is decided by samples and nothing else.**

- Digital sound is a stream of samples, and the sound card takes exactly
  44,100 or 48,000 of them every second. That is the sound's own clock, and
  it does not stop when the interface is busy.
- The engine produces that stream of samples directly. The sample each beat
  starts on is calculated, not waited for.
- A beat is rarely a whole number of samples. At 97 BPM and 44,100 samples a
  second, a beat is 27,278.35 samples. Each beat is rounded to a whole
  number and the fraction is carried into the next, so the error does not
  add up however long it runs.
- The engine mixes the sounds into the stream itself. Tails ring on into the
  next beat, and overlapping sounds are summed and then soft-limited, so
  nothing is cut off and nothing clips.
- A bar is a table: which sound, where in the bar, how loud. Accents,
  subdivisions, drum grooves and spoken counts are all just different tables.
  A spoken count can be given a lead time, so the vowel of "one, two, three,
  four" lands on the beat.

The code is C++17 and depends only on the standard library. On iOS, Android
and HarmonyOS it is compiled into the app. On the web it is compiled to
WebAssembly and runs on the browser's audio thread. All four platforms use
the same source, not four implementations.

To hear it, open the
[online metronome at 97 BPM](https://www.musicadept.com/en/tools/metronome/?bpm=97).

## Measured results

The scripts and result tables for everything below are in [bench](./bench),
and you can run them yourself. The per-beat data is attached to the release.

**It does not drift, however long it runs.** We took 60 configurations (two
sample rates, ten tempos from 30 to 300 BPM, and no subdivision, triplets or
sixteenths), rendered eight hours of beats for each, and compared every beat
with its ideal position.

| Check | Result |
|---|---|
| Beat starts, 4,034,892 in total | At most 1 sample from the ideal position, about 0.02 ms |
| Including subdivisions, 10,759,692 clicks | At most 1.293 samples, about 0.03 ms |
| Three configurations rendered for 24 hours | Beat starts still at most 1 sample |

**The web version and the app are the same thing.** We took the WebAssembly
file our site actually serves and rendered the same 60 configurations for
eight hours each. Every click landed on the same sample as in the native
build.

**Side by side with timers.** Same computer, same browser (Chrome 159),
97 BPM, five minutes and 485 beats for each method. "Interval error" is the
maximum beat-interval error: the largest difference between the gap from one
beat to the next and the ideal gap.

| Method | Machine idle | Interface stalling |
|---|---|---|
| Timer | 267–272 ms early in total after five minutes | Still about 270 ms early in total; interval error up to 133–149 ms |
| Self-correcting timer | No accumulated drift; interval error up to about 5 ms | Interval error up to 128–139 ms |
| Scheduling ahead | Interval error up to 0.015 ms | No beats missing; interval error up to 33–49 ms |
| Sample-accurate (this engine) | Interval error up to 0.015 ms | Same as idle, no beats missing |

"Interface stalling" means we blocked the main thread for 80 to 150 ms about
once a second. All four methods ran at 48 kHz with the same 30 ms click, three
to five runs each; ranges are over the runs. The scheduling-ahead run looked
100 ms ahead; other settings would give other results. A variant of it that
also schedules the end of each click lost 1 to 3 of the 485 beats. Full
conditions and the record of every beat are in
[bench/timer-baseline/v2](./bench/timer-baseline/v2). The write-up, with
charts and the code of each method, is
[Common Web Metronome Implementations, Measured Beat by Beat](https://www.musicadept.com/en/learn/web-audio-metronome-timing/).

**Played out loud and recorded back.** On a MacBook Pro we played the web
metronome through the speakers at 97 BPM and recorded it with the built-in
microphone for 15 minutes. We detected 1,457 beats with none missing between
the first and the last, and the largest difference between a beat interval
and the mean interval was about 0.015 ms.

The first two checks measure where beats sit in the generated audio. They do
not include the delay added by speakers or Bluetooth headphones. We publish
per-beat data for the offline tests, the detection record of every run for
the browser comparison, and the method and a summary for the recording.

## Quick start

```sh
cmake -B build && cmake --build build
(cd build && ctest --output-on-failure)
```

With Visual Studio and other multi-config generators, add `--config Release`
to the build command and `-C Release` to `ctest`. You can also copy
`include/metronome_core.h` and `src/metronome_core.cpp` into your project;
there is nothing else to build.

Ten seconds of clicks at 120 BPM, written to a WAV file:

```cpp
#include "metronome_core.h"
#include <cmath>

int main() {
    auto* m = metronome_core_create(44100);
    float tick[441];
    for (int i = 0; i < 441; ++i)
        tick[i] = 0.5f * std::sin(0.25f * i) * (1.0f - i / 441.0f);
    metronome_core_set_sound(m, METRONOME_SOUND_CLICK, tick, 441);
    metronome_core_start(m, 120.0, 4, 4, 0, nullptr, 0);
    const int n = metronome_core_export_wav(m, 10.0, "click.wav");
    metronome_core_destroy(m);
    return n == 441000 ? 0 : 1;
}
```

- The same example as a buildable program: [examples/render_wav](./examples/render_wav).
- In the browser: [examples/web](./examples/web). It needs HTTPS or
  localhost. Build the WebAssembly file with [wasm/build.sh](./wasm).
- A longer explanation: [How it works](./docs/how-it-works.md).
- The API is documented in [metronome_core.h](./include/metronome_core.h).

## What is in this repository

| Directory | Contents |
|---|---|
| `include`, `src` | The engine: one header and one source file |
| `test` | Regression tests. When we rewrote the engine we kept the previous version, and the new one must match it sample for sample |
| `examples` | Two examples: render a WAV, and run in a browser |
| `wasm` | The WebAssembly build script, and a sample-by-sample comparison of the web and native builds |
| `bench` | Scripts, results and data for the measurements above |
| `sounds` | Three click sounds |

Not included: the platform layer that gets audio to the speaker (the engine
hands you a buffer of samples and playing it is up to you; the browser
example shows one way), the app's drum grooves and spoken-count recordings,
and a user interface. The engine may allocate memory at the start of a beat,
so check that first if you have hard real-time requirements.

## License

Code is under Apache-2.0. Benchmark data and charts are under CC BY 4.0.
The MusicAdept name and logo are not covered; see
[TRADEMARKS.md](./TRADEMARKS.md). Neither is the app screenshot below; see
[NOTICE](./NOTICE).

This repository is a one-way export of our internal code. Bug reports and
reproduction cases are welcome. We are not taking pull requests yet.

## About MusicAdept

MusicAdept is our app for musicians, on iPhone, iPad, Android and HarmonyOS.
Besides the metronome it has a tuner, ear training and a sheet music library.
This is the metronome in the app, running this engine.

<p>
  <a href="https://www.musicadept.com/en/download/"><img src="./docs/images/app-metronome.en.jpg" width="260" alt="The metronome in the MusicAdept app"></a>
</p>

- [Get the MusicAdept app](https://www.musicadept.com/en/download/)
- Web tools, nothing to install:
  [online metronome](https://www.musicadept.com/en/tools/metronome/),
  [online tuner](https://www.musicadept.com/en/tools/tuner/),
  [tap tempo](https://www.musicadept.com/en/tools/tap-tempo/),
  [tempo markings](https://www.musicadept.com/en/tools/tempo-markings/)
- Website: [www.musicadept.com](https://www.musicadept.com/en/)
