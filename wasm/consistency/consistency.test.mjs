// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Does the WebAssembly build produce the same sound as the native core?
//
// Runs wasm/metronome.wasm through examples/web/worklet.js in a stand-in AudioWorklet environment, 128 frames at a time as a
// browser would, and compares samples and beats with a reference rendered by the native core, 4096 frames at a time.
//
// Tolerance: up to an amplitude of 0.9 every float32 must be identical. Above 0.9 (soft limiter active) 1.2e-7 is allowed,
// two float32 steps between 0.5 and 1. The README in this directory explains where the difference comes from.
//
// Environment variables: METRONOME_WASM, METRONOME_WORKLET (files under test), METRONOME_REF_DIR (another reference,
// see gen-metronome-ref.mjs).
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { gunzipSync } from 'node:zlib';
import { CASES, classicSounds, framesOf, positionsOf, soundsDir, soundsOf, stepsOf } from './cases.mjs';

const TOLERANCE = 0;
const LIMITER_TOLERANCE = 1.2e-7;
const KNEE = 0.9; // kKnee in metronome_core.cpp
const BLOCK = 128;

const path = (rel) => fileURLToPath(new URL(rel, import.meta.url));
const wasmBytes = readFileSync(process.env.METRONOME_WASM || path('../metronome.wasm'));
const workletSrc = readFileSync(process.env.METRONOME_WORKLET || path('../../examples/web/worklet.js'), 'utf8');
const refDir = process.env.METRONOME_REF_DIR || path('./ref');
const expected = JSON.parse(readFileSync(`${refDir}/expected.json`, 'utf8'));

/** Loads worklet.js in a stand-in AudioWorklet environment. Returns the processor class, the engine class and the sandbox (to set currentFrame). */
function loadWorklet(sampleRate) {
  const registered = {};
  const sandbox = {
    sampleRate,
    currentFrame: 0,
    WebAssembly,
    AudioWorkletProcessor: class {
      constructor() {
        this.messages = [];
        this.port = { postMessage: (m) => this.messages.push(JSON.parse(JSON.stringify(m))), onmessage: null };
      }
    },
    registerProcessor: (name, cls) => { registered[name] = cls; },
  };
  vm.createContext(sandbox);
  vm.runInContext(workletSrc, sandbox, { filename: 'worklet.js' });
  return { Processor: registered.metronome, Engine: sandbox.MetronomeEngine, sandbox };
}

const wasmCopy = () => wasmBytes.buffer.slice(wasmBytes.byteOffset, wasmBytes.byteOffset + wasmBytes.byteLength);

function newProcessor(rate) {
  const w = loadWorklet(rate);
  const node = new w.Processor({ processorOptions: { wasm: wasmCopy() } });
  assert.deepEqual(node.messages.shift(), { type: 'ready' });
  return { node, sandbox: w.sandbox, send: (m) => node.port.onmessage({ data: m }) };
}

/** Asks for audio block by block like a browser. Returns the samples; beats are in node.messages. */
function pull(p, frames, startFrame = 0) {
  const out = new Float32Array(frames);
  for (let done = 0; done < frames; done += BLOCK) {
    const n = Math.min(BLOCK, frames - done);
    const block = new Float32Array(n);
    p.sandbox.currentFrame = startFrame + done;
    p.node.process([], [[block]]);
    out.set(block, done);
  }
  return out;
}

function renderCase(c) {
  const frames = framesOf(c);
  const sounds = soundsOf(c);
  if (c.api === 'legacy') {
    // the simple interface is not reachable by message, so call the engine directly
    const w = loadWorklet(c.rate);
    const engine = new w.Engine(wasmCopy(), c.rate);
    sounds.forEach((pcm, slot) => engine.setSlot(slot, pcm));
    engine.startLegacy({ bpm: c.bpm, beats: c.beats, unit: c.unit, accent: c.accent, subdivision: positionsOf(c) });
    const out = new Float32Array(frames);
    const events = [];
    for (let done = 0; done < frames; done += BLOCK) {
      const n = Math.min(BLOCK, frames - done);
      engine.render(out, done, n, (off, index) => events.push([done + off, index]));
    }
    return { out, events };
  }
  const p = newProcessor(c.rate);
  p.send({ type: 'sounds', slots: sounds.map((pcm, slot) => ({ slot, pcm })) });
  p.send({ type: 'start', id: 7, bpm: c.bpm, beats: c.beats, unit: c.unit, steps: stepsOf(c) });
  const out = pull(p, frames);
  const events = p.node.messages.filter((m) => m.type === 'beat').map((m) => {
    assert.equal(m.id, 7);
    return [m.frame, m.index];
  });
  assert.deepEqual(p.node.messages.filter((m) => m.type !== 'beat'), []);
  return { out, events };
}

function readRef(name) {
  const raw = gunzipSync(readFileSync(`${refDir}/${name}.f32.gz`));
  return new Float32Array(raw.buffer.slice(raw.byteOffset, raw.byteOffset + raw.byteLength));
}

let worst = 0;
for (const c of CASES) {
  test(`matches the native core sample for sample: ${c.name}`, (t) => {
    const ref = readRef(c.name);
    const want = expected.cases[c.name];
    assert.equal(ref.length, framesOf(c), 'the reference does not fit this setup: run gen-metronome-ref.mjs again');
    const got = renderCase(c);
    assert.equal(got.out.length, ref.length);
    let maxDiff = 0;
    let firstBad = -1;
    let nonZero = 0;
    let peak = 0;
    let diffCount = 0;
    let minAbsWhereDiff = Infinity;
    for (let i = 0; i < ref.length; i++) {
      const d = Math.abs(got.out[i] - ref[i]);
      if (d > 0) { diffCount++; minAbsWhereDiff = Math.min(minAbsWhereDiff, Math.abs(ref[i])); }
      if (d > maxDiff) maxDiff = d;
      const limit = Math.abs(ref[i]) > KNEE ? LIMITER_TOLERANCE : TOLERANCE;
      if (d > limit && firstBad < 0) firstBad = i;
      if (ref[i] !== 0) nonZero++;
      if (Math.abs(ref[i]) > peak) peak = Math.abs(ref[i]);
    }
    worst = Math.max(worst, maxDiff);
    t.diagnostic(`${ref.length} frames, ${nonZero} not zero, peak ${peak.toFixed(4)}, largest difference ${maxDiff}, ${diffCount} samples differ${diffCount ? ` (lowest amplitude among them ${minAbsWhereDiff.toFixed(4)})` : ''}, ${want.events.length} beats`);
    assert.ok(nonZero > 1000, 'the reference is almost silent');
    assert.equal(firstBad, -1, `first mismatch at frame ${firstBad}, largest difference ${maxDiff} (allowed: ${TOLERANCE} up to 0.9, ${LIMITER_TOLERANCE} above)`);
    // beats: same frame and same index in the measure
    assert.deepEqual(got.events, want.events);
    assert.ok(want.events.length >= 4);
    assert.deepEqual(want.events[0], [0, 0]);
  });
}

test('the setup with long sounds does reach the soft limiter', () => {
  const ref = readRef('4-4_300_sixteenths_long-sounds');
  let peak = 0;
  for (const v of ref) peak = Math.max(peak, Math.abs(v));
  assert.ok(peak > 0.9 && peak <= 1, `peak ${peak}`);
});

test('stopping or changing the rhythm fades to zero first', () => {
  const rate = 44100;
  const p = newProcessor(rate);
  const sounds = soundsOf({ sounds: 'long', rate });
  p.send({ type: 'sounds', slots: sounds.map((pcm, slot) => ({ slot, pcm })) });
  const cfg = { type: 'start', id: 1, bpm: 120, beats: 4, unit: 4, steps: [[0, 0, 0, 1], [1, 0, 1, 1], [2, 0, 1, 1], [3, 0, 1, 1]] };
  p.send(cfg);
  const a = pull(p, BLOCK * 20); // still sounding: half-second sounds, 58 ms in
  assert.ok(Math.abs(a[a.length - 1]) > 0.05);

  // change: fade (6 ms = 265 frames), silence, restart from beat 1 with the new id
  p.node.messages.length = 0;
  p.send({ ...cfg, id: 2, bpm: 90 });
  const b = pull(p, BLOCK * 6, BLOCK * 20);
  const fade = Math.round(rate * 0.006);
  for (let i = 1; i < fade; i++) assert.ok(Math.abs(b[i]) <= 1 - i / fade + 1e-6, `frame ${i} of the fade exceeds the envelope`);
  for (let i = fade; i < BLOCK * 3; i++) assert.equal(b[i], 0, `frame ${i} should be zero`);
  const beats = p.node.messages.filter((m) => m.type === 'beat');
  assert.deepEqual(beats[0], { type: 'beat', id: 2, frame: BLOCK * 23, index: 0 }); // the fade takes 3 blocks; the new rhythm starts on the next one
  assert.ok(Math.abs(b[BLOCK * 3 + 40]) > 0.05);

  // stop: same fade, then a stopped message, then only zeros and no beats
  p.node.messages.length = 0;
  p.send({ type: 'stop' });
  const c = pull(p, BLOCK * 8, BLOCK * 26);
  for (let i = fade; i < c.length; i++) assert.equal(c[i], 0);
  assert.deepEqual(p.node.messages, [{ type: 'stopped' }]);
});

test('a broken wasm is reported as an error message', () => {
  const w = loadWorklet(44100);
  const node = new w.Processor({ processorOptions: { wasm: new ArrayBuffer(8) } });
  assert.equal(node.messages[0].type, 'error');
  const block = new Float32Array(BLOCK);
  assert.equal(node.process([], [[block]]), true);
  assert.ok(block.every((v) => v === 0));
});

test('the sound files are the ones the reference was made with', () => {
  const want = {
    accent: 'f09bdabb7c8e52c625ec8bcc86f52ab94b66afd5b0809091e12a59f317443be6',
    click: '1b99aa06a70e66565e5696f9fc91d638ec55af40a86dcf8e94ded713d01bcca2',
    sub: '9a09ce59a5620545f36b9f4bd55a28de37487ed4fdaac1421ad228bc78b34e7c',
  };
  for (const [name, sha256] of Object.entries(want)) {
    assert.equal(createHash('sha256').update(readFileSync(join(soundsDir, `${name}.wav`))).digest('hex'), sha256, `${name}.wav`);
  }
  assert.deepEqual(classicSounds().map((pcm) => pcm.length), [1103, 882, 529]);
});

test.after(() => {
  console.log(`# ${CASES.length} setups, largest difference ${worst} (allowed: ${TOLERANCE} up to an amplitude of 0.9, ${LIMITER_TOLERANCE} above)`);
});
