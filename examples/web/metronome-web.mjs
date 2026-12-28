// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// The parts of the browser example that do not touch the browser: step tables, reading WAV files, resampling.
// Also used by the tests in wasm/consistency.

export const MIN_BPM = 30;
export const MAX_BPM = 300;

/** Sample rate of the files in sounds/ and the preferred output rate */
export const CORE_SAMPLE_RATE = 44100;

/** Subdivisions: positions within a beat, as fractions of it */
export const SUBDIVISIONS = [
  { id: 'none', positions: [] },
  { id: 'eighths', positions: [1 / 2] },
  { id: 'triplets', positions: [1 / 3, 2 / 3] },
  { id: 'sixteenths', positions: [1 / 4, 1 / 2, 3 / 4] },
  { id: 'eighthTwoSixteenths', positions: [1 / 2, 3 / 4] },
  { id: 'twoSixteenthsEighth', positions: [1 / 4, 1 / 2] },
  { id: 'dottedEighthSixteenth', positions: [3 / 4] },
  { id: 'sixteenthDottedEighth', positions: [1 / 4] },
];

/** Sound slots */
export const SLOT_ACCENT = 0;
export const SLOT_CLICK = 1;
export const SLOT_SUB = 2;

/**
 * Step table of a plain click: accent (beat 1 only, if enabled) or regular beat at the top of each beat, subdivision
 * sounds in between. Returns [[beat, position in beat, slot, gain], ...].
 */
export function clickSteps({ beats, accent, positions = [] }) {
  const subs = positions.filter((p) => p > 0 && p < 1).sort((a, b) => a - b);
  const n = beats < 1 ? 1 : beats;
  const steps = [];
  for (let b = 0; b < n; b++) {
    steps.push([b, 0, accent && b === 0 ? SLOT_ACCENT : SLOT_CLICK, 1]);
    for (const p of subs) steps.push([b, p, SLOT_SUB, 1]);
  }
  return steps;
}

/** Whole BPM within the range; null if it is not a number */
export function clampBpm(value) {
  const n = Math.round(Number(value));
  return Number.isFinite(n) ? Math.min(MAX_BPM, Math.max(MIN_BPM, n)) : null;
}

/** Reads a 16-bit PCM WAV; several channels are averaged to mono. Returns { sampleRate, pcm: Float32Array }. */
export function parseWav(arrayBuffer) {
  const v = new DataView(arrayBuffer);
  const tag = (o) => String.fromCharCode(v.getUint8(o), v.getUint8(o + 1), v.getUint8(o + 2), v.getUint8(o + 3));
  if (v.byteLength < 12 || tag(0) !== 'RIFF' || tag(8) !== 'WAVE') throw new Error('not a WAV file');
  let fmt = null;
  let o = 12;
  while (o + 8 <= v.byteLength) {
    const id = tag(o);
    const size = v.getUint32(o + 4, true);
    const body = o + 8;
    if (id === 'fmt ') {
      fmt = { format: v.getUint16(body, true), channels: v.getUint16(body + 2, true), sampleRate: v.getUint32(body + 4, true), bits: v.getUint16(body + 14, true) };
    } else if (id === 'data') {
      if (!fmt || fmt.format !== 1 || fmt.bits !== 16 || fmt.channels < 1) throw new Error('unsupported WAV format');
      const frames = Math.floor(Math.min(size, v.byteLength - body) / (2 * fmt.channels));
      const pcm = new Float32Array(frames);
      for (let i = 0; i < frames; i++) {
        let s = 0;
        for (let c = 0; c < fmt.channels; c++) s += v.getInt16(body + (i * fmt.channels + c) * 2, true) / 32768;
        pcm[i] = s / fmt.channels;
      }
      return { sampleRate: fmt.sampleRate, pcm };
    }
    o = body + size + (size & 1);
  }
  throw new Error('WAV has no data');
}

/** Linear resampling. Only needed when the browser does not open its output at 44100 Hz. */
export function resampleLinear(pcm, from, to) {
  if (from === to || pcm.length === 0) return pcm;
  const n = Math.max(1, Math.round((pcm.length * to) / from));
  const out = new Float32Array(n);
  const step = from / to;
  for (let i = 0; i < n; i++) {
    const x = i * step;
    const a = Math.floor(x);
    const b = Math.min(a + 1, pcm.length - 1);
    out[i] = a >= pcm.length ? 0 : pcm[a] + (pcm[b] - pcm[a]) * (x - a);
  }
  return out;
}
