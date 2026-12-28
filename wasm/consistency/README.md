# WebAssembly against native

`consistency.test.mjs` runs `wasm/metronome.wasm` through `examples/web/worklet.js` in
Node, with a minimal stand-in for the AudioWorklet environment. For each of the eight
setups in `cases.mjs` it compares the output with the native engine, sample by sample
and beat by beat. It also checks that stopping and changing the rhythm fade out without
a step, and that the three sound files are the ones the reference was made with.

```sh
wasm/build.sh
node --test wasm/consistency/consistency.test.mjs                # against the stored reference

node wasm/consistency/gen-metronome-ref.mjs                      # native reference from your own compiler
METRONOME_REF_DIR=wasm/consistency/out node --test wasm/consistency/consistency.test.mjs
```

The stored reference in `ref/` was rendered by Apple clang 21 on arm64. Nothing is
skipped: if a file is missing, the test fails.

## The one known difference

Beat positions are identical in all setups. Samples up to an amplitude of 0.9 are
identical too, and the test requires that. Above 0.9 the engine's soft limiter is
active and the two builds may differ in the last bits of the float32 value. The test
allows 1.2e-7 there.

Against the stored reference, seven of the eight setups match in every sample. In the
one that drives the limiter hard (`4-4_300_sixteenths_long-sounds`), 795 of 52,920
samples differ by one float32 step (about 6e-8). There are two causes:

1. The limiter uses `tanh`, and the math library that Emscripten links rounds some
   values differently from the one on macOS.
2. On arm64 the native compiler fuses a multiplication and an addition into one
   instruction with a single rounding. WebAssembly has no such instruction.

To see the second cause, turn that fusion off and compare again. Fewer samples
differ:

```sh
METRONOME_REF_CXXFLAGS=-ffp-contract=off node wasm/consistency/gen-metronome-ref.mjs
METRONOME_REF_DIR=wasm/consistency/out node --test wasm/consistency/consistency.test.mjs
```

Not covered: steps with a gain other than 1. With such gains the second cause could
also change samples below 0.9 by one step.
