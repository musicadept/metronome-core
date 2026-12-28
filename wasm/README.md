# WebAssembly build

`build.sh` compiles the engine to `wasm/metronome.wasm`. It needs
[Emscripten](https://emscripten.org/). We use version 7.0.1.

```sh
wasm/build.sh
```

The repository does not include the compiled file.

## Is this the build used on the website?

On 2026-12-28 the online metronome loaded a `metronome.wasm` of 33,805 bytes with
this SHA-256:

    65a49bb83f75dba3ab05b526e11e68d7eb179b2041564b1474802c448a093577

Compiling this repository with Emscripten 7.0.1 (the Homebrew package, on an
Apple M3 Pro) gives the same bytes. To check, compare the hash that `build.sh`
prints with the file the page loads (see the network panel of your browser).

A different hash does not mean different behavior. Another Emscripten version, or
the same version from another package, may generate other bytes. The tests in
[consistency](./consistency) compare the output itself.

The website's `worklet.js` and the one in [examples/web](../examples/web) contain
the same code; their comments differ, so their hashes do too.

## Consistency with the native build

```sh
node --test wasm/consistency/consistency.test.mjs
```

This renders eight setups through `worklet.js` and `metronome.wasm`, 128 frames at a
time, and compares every sample and every beat with a stored reference from the
native build. See [consistency](./consistency).
