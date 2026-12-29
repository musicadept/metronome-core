// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// The click used by all four pages: 30 ms of a 1000 Hz sine, peak 0.5. The first sample is already far above the detection
// threshold, so the start of a click is never ambiguous.
const SAMPLE_RATE = 48000; // the same as sampleRate in config.mjs

function clickSamples(sampleRate) {
  const x = new Float32Array(Math.round(sampleRate * 0.03));
  for (let i = 0; i < x.length; i++) x[i] = 0.5 * Math.sin((2 * Math.PI * 1000 * (i + 1)) / sampleRate);
  return x;
}

function clickBuffer(ctx) {
  const samples = clickSamples(ctx.sampleRate);
  const buffer = ctx.createBuffer(1, samples.length, ctx.sampleRate);
  buffer.copyToChannel(samples, 0);
  return buffer;
}
