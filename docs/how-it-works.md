# How it works

English | [简体中文](./how-it-works.zh-CN.md)

The engine answers one question for its host: what do the next N samples sound
like? It knows the tempo, the meter and a table of sounds, and it keeps its place in
the music between calls. Everything below follows from that.

## Counting samples instead of watching a clock

Digital audio is a fixed number of samples per second. If you know on which sample a
click has to start, the audio hardware takes care of the timing.

A timer in an app works differently. It asks the operating system or the browser to
call back "in 618 ms", and the callback arrives when the thread is free. Our
[comparison of four browser methods](../bench/timer-baseline) shows what that does to
a beat when the page is busy.

So the engine never looks at a clock. The host asks for a block of samples (128 in a
browser, often a few hundred on a phone), and the engine writes them and moves its
position forward. Beats fall on the same samples whatever the block size is.

## Beats that are not a whole number of samples

One beat lasts

    sample rate x 60 / bpm x 4 / beat unit    samples

The tempo counts quarter notes. At 44,100 Hz and 120 BPM a quarter-note beat is
exactly 22,050 samples. At 97 BPM it is 27,278.35. A click has to start on a whole
sample, so something has to be rounded.

Rounding each beat on its own would be wrong: dropping 0.35 of a sample every time
adds up. The engine keeps the fraction instead:

    accumulator += samples per beat
    this beat    = floor(accumulator)
    accumulator -= this beat

At 97 BPM most beats are 27,278 samples long and roughly every third is 27,279. Each
beat starts at the ideal position rounded down, so it is at most one sample early and
never late, however long the engine runs.

Why "at most one sample" and not "less than one"? The accumulator is a binary
floating-point number. Where the exact sum would be a whole number, the stored sum can
be a tiny bit smaller, and rounding down then gives the sample before. At 97 BPM and
44,100 Hz this shows up on beat 97: it should start on frame 2,646,000 and starts on
2,645,999.

## Subdivisions

A subdivision is a position within a beat, such as 1/3 and 2/3 for triplets. The
engine multiplies it by the length of this beat, which is already a whole number, and
rounds to the nearest sample. Three small errors meet here: the start of the beat (0
to 1 sample early), its length (less than 1 sample off, scaled by the position), and
the final rounding (up to half a sample). The largest total we measured is about 1.293
samples, or 0.027 ms.

Computing each subdivision from the start of the piece would make this smaller. We
kept the simpler rule because the difference cannot be heard and changing it would
move every existing pattern.

## A table of steps

A rhythm is a list of steps. Each has a beat, a position within that beat, a sound
slot and a gain:

    beat 0, position 0,   slot 0 (accent), gain 1
    beat 0, position 0.5, slot 2 (soft),   gain 1
    beat 1, position 0,   slot 1 (click),  gain 1
    ...

The table loops. Several steps may share a position, and the table may be longer than
one measure, so a two-bar drum groove is the same kind of object as a plain click.
There are 16 slots. `metronome_core_start` builds such a table for the common case;
`metronome_core_start_pattern` takes your own.

## Mixing

Each step that is reached starts a voice, which plays its sound to the end. All
voices are added up, so a long sound rings on into the next beat instead of being cut
off with an audible click. `start_pattern` allows 32 voices at once and `start` allows
16. If the limit is reached, a voice is dropped to make room; ordinary rhythms stay far
below it.

Loud sounds can add up to more than full scale. Above 0.9 the sum goes through a
smooth `tanh` curve that never reaches 1. Below 0.9 nothing is changed.

**Choke groups.** A closing hi-hat silences an open one. Sounds in the same group fade
out their predecessors over 30 ms. A one-way member silences the group without
belonging to it, so repeated closed hits do not cut each other.

## Lead time

Some sounds should not start on the beat. In a spoken "three" the vowel should land on
the beat, and the consonant comes before it. A slot can have a lead time in frames,
and the engine starts the sound that much earlier, if necessary in the previous beat.
If the very first beat needs a lead, playback opens with a short lead-in so that
nothing is cut off. Finding the right lead for a sound is up to you; the engine does
not analyze it.

## Telling the screen

`metronome_core_render` also returns where in the block each beat starts. The host
turns that into a time on its own audio clock and draws the beat when the time comes.
In the browser example the worklet posts the frame number and the page compares it with
`AudioContext.currentTime`. The screen may be a frame late, but it cannot disturb the
sound.

## Threads and memory

Sounds and rhythm may only be changed while nothing is rendering. The engine has no
locks, so the host has to see to that. In an AudioWorklet it comes for free, because
messages are handled between two render calls.

Entering a beat builds the list of triggers for that beat, and that may allocate
memory. Do not count on it for hard real-time use.

## What was measured

[bench](../bench) has the numbers, the scripts and the limits of each test. In short:
the offline test covers the samples the engine generates. What happens after that, in
the mixer, the driver, the speaker or a Bluetooth link, belongs to the device.
