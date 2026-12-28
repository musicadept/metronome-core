// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Long-run beat timing test of the metronome core: the recorder for the WebAssembly build. See the bench README.
//
// Same setup and output as metronome_bench.cpp (<out>.beats.i64 / <out>.clicks.i64 + one line of JSON). The
// difference is what is under test: the two files a browser page loads,
//   metronome.wasm   the core compiled with Emscripten
//   worklet.js       the audio-thread code
// worklet.js runs in a minimal stand-in for the AudioWorklet environment. Like a browser, it is asked for 128 frames
// at a time with currentFrame set along the audio timeline. Beats come from its { type: 'beat', frame } messages.
// No real browser, sound card or page main thread is involved.
//
// Usage: node wasm_bench.mjs --wasm <metronome.wasm> --worklet <worklet.js> --rate 44100 --bpm 97 --sub none --seconds 3600 --out <prefix>
// Uses only Node built-in modules (Node 18+).
import { closeSync, openSync, readFileSync, writeSync } from 'node:fs';
import vm from 'node:vm';

const BEAT_AMP = Math.fround(0.8);
const SUB_AMP = Math.fround(0.4);
const BLOCK = 128;
const SUBS = { none: [], eighths: [1 / 2], triplets: [1 / 3, 2 / 3], sixteenths: [1 / 4, 1 / 2, 3 / 4] };

function parseArgs(argv) {
  const a = { rate: 44100, bpm: 120, beats: 4, sub: 'none', seconds: 3600, out: '', wasm: '', worklet: '' };
  for (let i = 0; i < argv.length; i += 2) {
    const k = argv[i].replace(/^--/, '');
    if (!(k in a) || i + 1 >= argv.length) throw new Error(`bad argument ${argv[i]}`);
    a[k] = typeof a[k] === 'number' ? Number(argv[i + 1]) : argv[i + 1];
  }
  if (!a.out || !a.wasm || !a.worklet) throw new Error('--out, --wasm and --worklet are required');
  if (!(a.sub in SUBS)) throw new Error(`unknown --sub ${a.sub}`);
  return a;
}

// Click step table, same as in metronome_bench.cpp (first-beat accent off)
function clickSteps(beats, positions) {
  const steps = [];
  for (let b = 0; b < beats; b++) {
    steps.push([b, 0, 1, 1]);
    for (const p of positions) steps.push([b, p, 2, 1]);
  }
  return steps;
}

class I64Writer {
  constructor(path) {
    this.fd = openSync(path, 'w');
    this.buf = new BigInt64Array(65536);
    this.n = 0;
  }
  put(v) {
    this.buf[this.n++] = BigInt(v);
    if (this.n === this.buf.length) this.flush();
  }
  flush() {
    if (this.n) writeSync(this.fd, new Uint8Array(this.buf.buffer, 0, this.n * 8)); // assumes a little-endian machine
    this.n = 0;
  }
  close() {
    this.flush();
    closeSync(this.fd);
  }
}

const a = parseArgs(process.argv.slice(2));
const wasmBytes = readFileSync(a.wasm);
const workletSrc = readFileSync(a.worklet, 'utf8');

// Stand-in AudioWorklet environment
const registered = {};
const beatFrames = [];
let otherMessages = 0;
const sandbox = {
  sampleRate: a.rate,
  currentFrame: 0,
  WebAssembly,
  AudioWorkletProcessor: class {
    constructor() {
      this.port = {
        postMessage: (m) => {
          if (m.type === 'beat') beatFrames.push(m.frame);
          else if (m.type !== 'ready') otherMessages++;
        },
        onmessage: null,
      };
    }
  },
  registerProcessor: (name, cls) => { registered[name] = cls; },
};
vm.createContext(sandbox);
vm.runInContext(workletSrc, sandbox, { filename: 'worklet.js' });
const node = new registered.metronome({
  processorOptions: { wasm: wasmBytes.buffer.slice(wasmBytes.byteOffset, wasmBytes.byteOffset + wasmBytes.byteLength) },
});
const send = (m) => node.port.onmessage({ data: m });
send({ type: 'sounds', slots: [
  { slot: 0, pcm: new Float32Array([BEAT_AMP]) },
  { slot: 1, pcm: new Float32Array([BEAT_AMP]) },
  { slot: 2, pcm: new Float32Array([SUB_AMP]) },
] });
const positions = SUBS[a.sub];
send({ type: 'start', id: 1, bpm: a.bpm, beats: a.beats, unit: 4, steps: clickSteps(a.beats, positions) });

const perBeat = 1 + positions.length;
const total = Math.round(a.seconds * a.rate);
const beatsOut = new I64Writer(`${a.out}.beats.i64`);
const clicksOut = new I64Writer(`${a.out}.clicks.i64`);
const block = new Float32Array(BLOCK);
const outputs = [[block]];
let beats = 0;
let clicks = 0;
let mismatches = 0;
let badAmp = 0;
let badGrouping = 0;
let subsSinceBeat = -1;
let nextBeat = 0; // next entry of beatFrames to check
const t0 = process.hrtime.bigint();
for (let done = 0; done < total; done += BLOCK) {
  const n = Math.min(BLOCK, total - done);
  sandbox.currentFrame = done;
  block.fill(0);
  node.process([], outputs);
  for (let i = 0; i < n; i++) {
    const x = block[i];
    const frame = done + i;
    const isEvent = nextBeat < beatFrames.length && beatFrames[nextBeat] === frame;
    if (x !== 0) {
      clicksOut.put(frame);
      clicks++;
      if (x === BEAT_AMP) {
        if (!isEvent) mismatches++;
        if (subsSinceBeat >= 0 && subsSinceBeat !== perBeat - 1) badGrouping++;
        subsSinceBeat = 0;
      } else if (x === SUB_AMP) subsSinceBeat++;
      else badAmp++;
    }
    if (isEvent) {
      beatsOut.put(frame);
      beats++;
      if (x !== BEAT_AMP) mismatches++;
      nextBeat++;
    }
  }
  if (nextBeat > 4096) { beatFrames.splice(0, nextBeat); nextBeat = 0; }
}
// Beats beyond `total` in the last block (when total is not a multiple of 128) are not counted
const renderSeconds = Number(process.hrtime.bigint() - t0) / 1e9;
beatsOut.close();
clicksOut.close();
const ok = mismatches === 0 && badAmp === 0 && badGrouping === 0 && otherMessages === 0 && beats > 0;
console.log(JSON.stringify({
  rate: a.rate, bpm: a.bpm, sub: a.sub, per_beat: perBeat, seconds: a.seconds, frames: total,
  block: 'wasm-worklet-128', beats, clicks, event_waveform_mismatches: mismatches, bad_amplitude: badAmp,
  bad_grouping: badGrouping, other_messages: otherMessages, checks_ok: ok, render_seconds: Number(renderSeconds.toFixed(2)),
  node: process.version,
}));
process.exit(ok ? 0 : 1);
