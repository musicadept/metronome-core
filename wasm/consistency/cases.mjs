// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Setups for the consistency test. gen-metronome-ref.mjs renders them with the native core; consistency.test.mjs renders
// the same input with the WebAssembly build. Regenerate the reference after changing anything here.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { SUBDIVISIONS, clickSteps, parseWav, resampleLinear } from '../../examples/web/metronome-web.mjs';

const pos = (id) => SUBDIVISIONS.find((s) => s.id === id).positions;

/**
 * sounds: 'classic' = the three files in sounds/; 'long' = synthetic long sounds (see longSounds) that pile up voices until
 *         the soft limiter and the voice cap are reached.
 * api:    'pattern' = metronome_core_start_pattern with a click step table; 'legacy' = the simple metronome_core_start.
 */
export const CASES = [
  { name: '4-4_120_accent', rate: 44100, sounds: 'classic', api: 'pattern', bpm: 120, beats: 4, unit: 4, accent: true, sub: 'none', seconds: 4 },
  { name: '6-8_90_accent', rate: 44100, sounds: 'classic', api: 'pattern', bpm: 90, beats: 6, unit: 8, accent: true, sub: 'none', seconds: 4 },
  { name: '3-4_72_triplets', rate: 44100, sounds: 'classic', api: 'pattern', bpm: 72, beats: 3, unit: 4, accent: false, sub: 'triplets', seconds: 4 },
  { name: '4-4_200_sixteenths_accent', rate: 44100, sounds: 'classic', api: 'pattern', bpm: 200, beats: 4, unit: 4, accent: true, sub: 'sixteenths', seconds: 3 },
  { name: '7-8_133_eighth-two-sixteenths', rate: 44100, sounds: 'classic', api: 'pattern', bpm: 133, beats: 7, unit: 8, accent: true, sub: 'eighthTwoSixteenths', seconds: 4 },
  { name: '2-4_60_eighths_legacy', rate: 44100, sounds: 'classic', api: 'legacy', bpm: 60, beats: 2, unit: 4, accent: true, sub: 'eighths', seconds: 4 },
  { name: '4-4_300_sixteenths_long-sounds', rate: 44100, sounds: 'long', api: 'pattern', bpm: 300, beats: 4, unit: 4, accent: true, sub: 'sixteenths', seconds: 1.2 },
  { name: '4-4_97_triplets_48k', rate: 48000, sounds: 'classic', api: 'pattern', bpm: 97, beats: 4, unit: 4, accent: true, sub: 'triplets', seconds: 3 },
];

export const positionsOf = (c) => pos(c.sub);
export const stepsOf = (c) => clickSteps({ beats: c.beats, accent: c.accent, positions: pos(c.sub) });
export const framesOf = (c) => Math.round(c.seconds * c.rate);

export const soundsDir = fileURLToPath(new URL('../../sounds/', import.meta.url));

/** The three sound files (44100 Hz): [accent, regular beat, subdivision] */
export function classicSounds() {
  return ['accent', 'click', 'sub'].map((n) => {
    const buf = readFileSync(join(soundsDir, `${n}.wav`));
    const { sampleRate, pcm } = parseWav(buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength));
    if (sampleRate !== 44100) throw new Error(`${n}.wav: expected 44100 Hz`);
    return pcm;
  });
}

/**
 * Synthetic long sounds: sawtooth with a linear decay, half a second, full scale. Only basic arithmetic, so the result is
 * the same on every machine. Each slot has its own period.
 */
export function longSounds(rate) {
  const n = Math.round(rate * 0.5);
  return [200, 147, 91].map((period) => {
    const pcm = new Float32Array(n);
    for (let i = 0; i < n; i++) pcm[i] = ((((i * 37) % period) - period / 2) / (period / 2)) * (1 - i / n);
    return pcm;
  });
}

/** For the setup that is not at 44100 Hz the sounds are resampled linearly, as the web page does */
export const soundsOf = (c) =>
  c.sounds === 'classic' ? classicSounds().map((p) => resampleLinear(p, 44100, c.rate)) : longSounds(c.rate);
