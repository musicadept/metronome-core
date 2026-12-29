// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Every parameter of the comparison, in one place. All four methods use exactly these values.
export const CONFIG = {
  sampleRate: 48000,           // passed to new AudioContext() by every page
  latencyHint: 'interactive',
  click: { frequencyHz: 1000, milliseconds: 30, amplitude: 0.5 }, // see pages/click.js
  detector: { threshold: 0.001, quietGapMs: 20 }, // a click starts at the first sample above the threshold after a quiet gap
  settleMs: 2000,              // from pressing start to counting
  backgroundSettleMs: 15000,   // additional wait after switching to another tab
  measuredSeconds: 300,        // beats per run = floor(measuredSeconds * bpm / 60)
  extraSeconds: 3,             // recorded beyond that, so that a late last beat is still seen
  busy: { minMs: 80, maxMs: 150, pauseMs: 1000 }, // spin this long, wait this long after the spin ended, repeat
  audibleMarker: { peak: 0.002, milliseconds: 30 }, // inaudible signal straight to the device, see tap.js
};
/** Seed of the stall lengths: the same for all methods in the same repetition */
export const seed = (rep, bpm) => 1000 * rep + bpm;
export const FLAGS = ['--headless=new', '--no-first-run', '--no-default-browser-check', '--use-mock-keychain', '--password-store=basic',
  '--disable-component-update', '--window-size=1200,900', '--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1',
  '--remote-debugging-pipe', '--enable-unsafe-extension-debugging'];
