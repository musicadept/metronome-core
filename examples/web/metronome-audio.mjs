// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Browser side of the example: fetches the files, sets up the audio nodes and sends commands to the audio thread.
// The sound itself is computed in worklet.js.
import { CORE_SAMPLE_RATE, clickSteps, parseWav, resampleLinear } from './metronome-web.mjs';

const url = (relative) => new URL(relative, import.meta.url).href;
/** Everything the page needs, relative to this file. Copy the files elsewhere and adjust the paths. */
export const FILES = {
  worklet: url('./worklet.js'),
  wasm: url('../../wasm/metronome.wasm'), // built by wasm/build.sh
  sounds: ['accent', 'click', 'sub'].map((n) => url(`../../sounds/${n}.wav`)), // slots 0, 1, 2
};

/** Why this page cannot play, or '' if it can */
export function unsupportedReason() {
  if (!window.isSecureContext) return 'AudioWorklet needs HTTPS or localhost.';
  if (typeof AudioContext === 'undefined' || typeof AudioWorkletNode === 'undefined' || typeof WebAssembly !== 'object') return 'This browser has no AudioWorklet or WebAssembly.';
  return '';
}

async function fetchBytes(address) {
  const r = await fetch(address);
  if (!r.ok) throw new Error(`${address}: HTTP ${r.status}`);
  return r.arrayBuffer();
}

/** Prefer 44100 Hz (the rate of the sound files); if the browser refuses, take its default */
function openAudioContext() {
  try { return new AudioContext({ sampleRate: CORE_SAMPLE_RATE, latencyHint: 'interactive' }); } catch { return new AudioContext(); }
}

const LOUDNESS_DRIVE = 2;

async function createMetronomeNode(context, onMessage) {
  const [wasm, ...wavs] = await Promise.all([FILES.wasm, ...FILES.sounds].map(fetchBytes));
  await context.audioWorklet.addModule(FILES.worklet);
  const node = new AudioWorkletNode(context, 'metronome', {
    numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [1],
    processorOptions: { wasm },
  });
  await new Promise((resolve, reject) => {
    node.port.onmessage = (e) => (e.data?.type === 'ready' ? resolve() : reject(new Error(e.data?.message || 'worklet failed')));
    node.onprocessorerror = () => reject(new Error('worklet failed'));
  });
  node.port.onmessage = (e) => onMessage(e.data);
  // The core runs at the output rate, so the sounds must be at that rate too
  const slots = wavs.map((w, slot) => {
    const { sampleRate, pcm } = parseWav(w);
    return { slot, pcm: resampleLinear(pcm, sampleRate, context.sampleRate) };
  });
  node.port.postMessage({ type: 'sounds', slots });
  // Loudness: the sounds already peak near full scale, so plain gain would clip. A tanh curve raises the average level
  // and keeps the peaks below full scale. It works sample by sample and does not move any click.
  const shaper = context.createWaveShaper();
  const curve = new Float32Array(2049);
  for (let i = 0; i < curve.length; i++) curve[i] = (Math.tanh((i / 1024 - 1) * LOUDNESS_DRIVE) / Math.tanh(LOUDNESS_DRIVE)) * 0.98;
  shaper.curve = curve;
  node.connect(shaper).connect(context.destination);
  return node;
}

/**
 * A small player.
 *   start({ bpm, beats, unit, accent, positions })   call it from a click handler, or the browser stays silent; while
 *                                                     playing, it switches to the new settings and restarts from beat 1
 *   stop()
 *   onBeat(index)     called when a beat is due on screen (0 = first beat of the measure)
 *   onError(message)
 */
export function createPlayer({ onBeat, onError }) {
  let context = null;
  let node = null;
  let setup = null;
  let playing = false;
  let session = 0; // increases with every start; the worklet sends it back, so late beats of an earlier start are ignored
  let queue = [];
  let animationFrame = 0; // the pending screen update; 0 = none. There is never more than one

  function onMessage(m) {
    if (m.type === 'beat') {
      if (playing && m.id === session) queue.push({ time: m.frame / context.sampleRate, index: m.index });
    } else if (m.type === 'stopped') {
      if (!playing) context.suspend().catch(() => {});
    } else if (m.type === 'error') {
      stop();
      onError(m.message);
    }
  }

  // The beat times are exact; the screen follows them at its own refresh rate
  function drawLoop() {
    animationFrame = requestAnimationFrame(drawLoop); // first, so that stop() inside onBeat cancels it
    const now = context.currentTime - (context.outputLatency || context.baseLatency || 0);
    while (queue.length && queue[0].time <= now) onBeat(queue.shift().index);
  }
  function startDrawing() {
    if (!animationFrame) animationFrame = requestAnimationFrame(drawLoop);
  }
  function stopDrawing() {
    cancelAnimationFrame(animationFrame);
    animationFrame = 0;
  }

  async function start({ bpm, beats, unit, accent, positions }) {
    const mine = ++session;
    playing = true;
    queue = [];
    try {
      context ??= openAudioContext();
      const resumed = context.resume(); // must be called inside the click handler, before any await
      setup ??= createMetronomeNode(context, onMessage).then((n) => { node = n; });
      await Promise.all([resumed, setup]);
      if (mine !== session || !playing) return; // stopped or changed while loading
      node.port.postMessage({ type: 'start', id: mine, bpm, beats, unit, steps: clickSteps({ beats, accent, positions }) });
      startDrawing(); // whichever start gets here first; earlier ones may have been overtaken while loading
    } catch (err) {
      if (!node) setup = null; // try loading again next time
      if (mine === session) { playing = false; stopDrawing(); onError(String(err?.message || err)); }
    }
  }

  function stop() {
    if (!playing) return;
    playing = false;
    session++;
    queue = [];
    stopDrawing();
    node?.port.postMessage({ type: 'stop' });
  }

  return { start, stop, get playing() { return playing; } };
}
