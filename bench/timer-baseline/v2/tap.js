// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Injected before the page's own scripts, the same for all four methods. The pages do not know about it and work without it.
// Anything connected to ctx.destination first goes through a bus, which splits in two: one path goes on to the destination
// with gain 0; the other feeds a detecting AudioWorklet that finds the start of every click, as a frame number of the audio
// stream. drive.mjs fills in the placeholder below with the values of config.mjs and a seed.
(() => {
  const cfg = __TAP_CFG__;
  const T = (window.__tap = { cfg, clicks: [], calls: [], jank: [], vis: [], states: [], mark: null, end: null });
  const connect = AudioNode.prototype.connect, start = AudioBufferSourceNode.prototype.start;
  // clicks: [frame of the first sample above the threshold, frames up to the last one above it, peak].
  // They stay on the audio thread until the driver asks, so the main thread gets no extra work.
  const code = `class Rec extends AudioWorkletProcessor {
    constructor() { super(); this.quiet = 1e9; this.clicks = []; this.gap = Math.round(sampleRate * ${cfg.detector.quietGapMs} / 1000);
      this.port.onmessage = (e) => { this.port.postMessage({ kind: e.data, frame: currentFrame, clicks: this.clicks }); this.clicks = []; }; }
    process(inputs) {
      const x = inputs[0] && inputs[0][0];
      if (!x) { this.quiet += 128; return true; }
      for (let i = 0; i < x.length; i++) {
        const v = Math.abs(x[i]);
        if (v > ${cfg.detector.threshold}) {
          if (this.quiet >= this.gap) this.clicks.push([currentFrame + i, 0, 0]);
          this.quiet = 0;
          const c = this.clicks[this.clicks.length - 1];
          if (c) { c[1] = currentFrame + i - c[0] + 1; if (v > c[2]) c[2] = v; }
        } else this.quiet++;
      }
      return true;
    } }
    registerProcessor('rec', Rec);`;
  const Native = window.AudioContext;
  window.AudioContext = class AudioContext extends Native {
    constructor(...a) {
      super(...a);
      T.ctx = this;
      T.bus = new GainNode(this);
      connect.call(connect.call(T.bus, new GainNode(this, { gain: 0 })), this.destination);
      this.addEventListener('statechange', () => T.states.push([performance.now(), this.state]));
      T.ready = this.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: 'text/javascript' }))).then(() => {
        const rec = (T.rec = new AudioWorkletNode(this, 'rec'));
        connect.call(T.bus, rec);
        connect.call(connect.call(rec, new GainNode(this, { gain: 0 })), this.destination);
        rec.port.onmessage = ({ data }) => { T.clicks.push(...data.clicks); T[data.kind] = data.frame; };
      });
    }
  };
  AudioNode.prototype.connect = function (dest, ...rest) {
    if (T.ctx && dest === T.ctx.destination) { connect.call(this, T.bus, ...rest); return dest; }
    return connect.call(this, dest, ...rest);
  };
  // Extra, not used for deviations: every start() the page calls, as [performance.now(), currentTime, when]
  AudioBufferSourceNode.prototype.start = function (when, ...r) {
    T.calls.push([performance.now(), this.context.currentTime, when ?? null]);
    return when === undefined ? start.call(this) : start.call(this, when, ...r);
  };
  document.addEventListener('visibilitychange', () => T.vis.push([performance.now(), document.visibilityState]));
  // Makes the browser treat the tab as playing audio without being audible: one smooth 30 ms bump per beat, peak 0.002
  // (-54 dBFS), with its energy below some tens of hertz. It has the length and spacing of a real click, bypasses the
  // detector, and runs in every scene so that all runs have the same audio graph around the page.
  T.marker = (bpm) => {
    const c = T.ctx, m = cfg.audibleMarker, b = c.createBuffer(1, Math.round((c.sampleRate * 60) / bpm), c.sampleRate);
    const x = b.getChannelData(0), n = Math.round((c.sampleRate * m.milliseconds) / 1000);
    for (let i = 0; i < n; i++) x[i] = (m.peak / 2) * (1 - Math.cos((2 * Math.PI * i) / n));
    const s = new AudioBufferSourceNode(c, { buffer: b, loop: true });
    connect.call(s, c.destination); start.call(s);
  };
  // Busy main thread: `pauseMs` after the previous spin ended, spin again for minMs to maxMs (pseudo-random, fixed seed).
  // Counting from the end makes the period about 1.08-1.15 s, so it does not lock to the 0.5 s beat of 120 BPM.
  T.startJank = () => {
    const { minMs, maxMs, pauseMs } = cfg.busy;
    let s = cfg.seed >>> 0;
    const rnd = () => { s = (Math.imul(s, 1664525) + 1013904223) >>> 0; return s / 4294967296; };
    const hog = () => {
      const want = minMs + (maxMs - minMs) * rnd(), t0 = performance.now();
      while (performance.now() - t0 < want);
      T.jank.push([t0, performance.now() - t0]);
      setTimeout(hog, pauseMs);
    };
    setTimeout(hog, pauseMs);
  };
  // The browser's own count of dropouts on the way to the device, where available: [events, seconds missing, seconds counted]
  T.playback = () => { const p = T.ctx.playbackStats; return p ? [p.underrunEvents, p.underrunDuration, p.totalDuration] : null; };
  // The two clocks at the same moment, to see how far the audio clock and performance.now() run apart
  T.clocks = () => { const t = T.ctx.getOutputTimestamp(); return [t.contextTime, t.performanceTime]; };
})();
