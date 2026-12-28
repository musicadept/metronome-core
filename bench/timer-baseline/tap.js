// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Injected before the page's own scripts. The page under test does not know about it and also works without it.
// What it does: anything connected to ctx.destination first goes through a bus, which splits in two:
//   one path goes on to the destination; the other feeds a detecting AudioWorklet that finds the start of every click, as a frame number of the audio stream.
// drive.mjs fills in the cfg placeholder below: { gapMs, outGain, jank, seed }
(() => {
  const cfg = __TAP_CFG__;
  const T = (window.__tap = { cfg, onsets: [], calls: [], jank: [], vis: [], states: [], mark: null, end: null });
  const connect = AudioNode.prototype.connect;
  const code = `class Rec extends AudioWorkletProcessor {
    constructor() { super(); this.quiet = 1e9; this.buf = []; this.gap = Math.round(sampleRate * ${cfg.gapMs} / 1000);
      this.port.onmessage = (e) => { this.port.postMessage({ kind: e.data, frame: currentFrame, onsets: this.buf }); this.buf = []; }; }
    process(inputs) {
      const x = inputs[0] && inputs[0][0];
      if (!x) { this.quiet += 128; return true; }
      for (let i = 0; i < x.length; i++) {
        if (Math.abs(x[i]) > 1e-3) { if (this.quiet >= this.gap) this.buf.push(currentFrame + i); this.quiet = 0; } else this.quiet++;
      }
      return true;
    } }
    registerProcessor('rec', Rec);`; // results stay on the audio thread and are sent only when the driver asks, so the main thread gets no extra work
  const Native = window.AudioContext;
  window.AudioContext = class AudioContext extends Native {
    constructor(...a) {
      super(...a);
      T.ctx = this;
      T.bus = new GainNode(this);
      connect.call(connect.call(T.bus, new GainNode(this, { gain: cfg.outGain })), this.destination);
      this.addEventListener('statechange', () => T.states.push([performance.now(), this.state]));
      T.ready = this.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: 'text/javascript' }))).then(() => {
        const rec = (T.rec = new AudioWorkletNode(this, 'rec'));
        connect.call(T.bus, rec);
        connect.call(connect.call(rec, new GainNode(this, { gain: 0 })), this.destination);
        rec.port.onmessage = ({ data }) => { T.onsets.push(...data.onsets); if (data.kind !== 'poll') T[data.kind] = data.frame; };
      });
    }
  };
  AudioNode.prototype.connect = function (dest, ...rest) {
    if (T.ctx && dest === T.ctx.destination) { connect.call(this, T.bus, ...rest); return dest; }
    return connect.call(this, dest, ...rest);
  };
  // Extra: how often the page called osc.start (two overlapping clicks are detected as one; this helps to reconcile counts). Not used for deviations.
  const start = OscillatorNode.prototype.start;
  OscillatorNode.prototype.start = function (when, ...r) {
    T.calls.push([performance.now(), this.context.currentTime, when ?? null]);
    return when === undefined ? start.call(this) : start.call(this, when, ...r);
  };
  document.addEventListener('visibilitychange', () => T.vis.push([performance.now(), document.visibilityState]));
  // Makes the browser treat the tab as playing audio without being audible: one smooth 30 ms bump per beat, peak 0.002 (-54 dBFS), with its energy below some tens of hertz.
  // It has the length and spacing of a real click, so it also shows whether short clicks are enough to count as playing audio. It bypasses the detection bus.
  T.marker = (bpm) => {
    const c = T.ctx, b = c.createBuffer(1, Math.round((c.sampleRate * 60) / bpm), c.sampleRate), x = b.getChannelData(0), n = Math.round(c.sampleRate * 0.03);
    for (let i = 0; i < n; i++) x[i] = 0.001 * (1 - Math.cos((2 * Math.PI * i) / n));
    const s = new AudioBufferSourceNode(c, { buffer: b, loop: true });
    connect.call(s, c.destination); s.start();
  };
  // Busy main thread: 1 second after the previous spin ended, spin again for 80-150 ms (fixed-seed pseudo-random).
  // Counting from the end makes the period about 1.08-1.15 s, so it does not lock to the 0.5 s beat of 120 BPM.
  T.startJank = () => {
    let s = cfg.seed >>> 0;
    const rnd = () => { s = (Math.imul(s, 1664525) + 1013904223) >>> 0; return s / 4294967296; };
    const hog = () => {
      const want = 80 + 70 * rnd(), t0 = performance.now();
      while (performance.now() - t0 < want);
      T.jank.push([t0, performance.now() - t0]);
      setTimeout(hog, 1000);
    };
    setTimeout(hog, 1000);
  };
})();
