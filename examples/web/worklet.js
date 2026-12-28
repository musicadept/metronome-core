// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// The audio thread of the browser example (AudioWorklet).
//
// It runs the metronome core, compiled to metronome.wasm. The browser asks for a small block of audio at a time and the
// core renders exactly that block. The core also reports on which frame of the block a beat starts; that is converted
// to a frame number on the audio timeline and posted to the page, which lights up the beat.
//
// This is a single static file that is not bundled and imports nothing, because not every browser supports imports
// inside an AudioWorklet. There is no fetch on the audio thread either, so the page fetches the .wasm bytes and passes
// them in as processorOptions.wasm. They are compiled and instantiated synchronously in the constructor.
//
// Threading (see metronome_core.h): sounds and rhythm may only change while nothing is rendering. Everything here runs
// on the audio thread, and messages are handled between two process() calls, so the two never overlap.
// No click on stop or change: the volume first fades to zero over 6 ms (the core keeps rendering and the result is
// scaled down), then playback stops or restarts from beat 1.
//
// Page to worklet:
//   { type: 'sounds', slots: [{ slot, pcm: Float32Array }] }   load sounds (stops at once if something is playing)
//   { type: 'start', id, bpm, beats, unit, steps: [[beat, position in beat, slot, gain], ...] }   start from beat 1; id is sent back
//   { type: 'stop' }
// Worklet to page:
//   { type: 'ready' } / { type: 'error', message }
//   { type: 'beat', id, frame, index }   frame = position on the audio timeline (/ sample rate = AudioContext time), index = beat in the measure
//   { type: 'stopped' }
//
// wasm/consistency/consistency.test.mjs loads this file in Node and compares its output with the native core.

/* global AudioWorkletProcessor, registerProcessor, sampleRate, currentFrame */

var MAX_BLOCK = 2048; // most frames rendered in one call (a browser block is 128)
var MAX_EVENTS = 16; // most beats recorded per block
var STEP_BYTES = 24; // MetronomeStep: int beat @0, double pos @8, int slot @16, float gain @20
var FADE_SECONDS = 0.006;

function MetronomeEngine(wasmBytes, rate) {
  var self = this;
  self.memory = null;
  // The standalone .wasm needs only four imports: a notice when memory grows, and three file functions that the C++ runtime uses to write errors to stderr (not needed here)
  var imports = {
    env: { emscripten_notify_memory_growth: function () {} },
    wasi_snapshot_preview1: {
      fd_write: function (fd, iov, iovcnt, pnum) {
        var v = new DataView(self.memory.buffer);
        var total = 0;
        for (var i = 0; i < iovcnt; i++) total += v.getUint32(iov + i * 8 + 4, true);
        v.setUint32(pnum, total, true);
        return 0;
      },
      fd_close: function () { return 0; },
      fd_seek: function () { return 70; },
    },
  };
  var instance = new WebAssembly.Instance(new WebAssembly.Module(wasmBytes), imports);
  var x = instance.exports;
  self.x = x;
  self.memory = x.memory;
  if (x._initialize) x._initialize();
  self.core = x.metronome_core_create(rate);
  self.outPtr = x.malloc(MAX_BLOCK * 4);
  self.offsetsPtr = x.malloc(MAX_EVENTS * 4);
  self.indicesPtr = x.malloc(MAX_EVENTS * 4);
  if (!self.core || !self.outPtr || !self.offsetsPtr || !self.indicesPtr) throw new Error('metronome core: out of memory');
}

// Loads one sound slot (the core copies it). pcm: mono Float32Array at the sample rate given at creation
MetronomeEngine.prototype.setSlot = function (slot, pcm) {
  var x = this.x;
  var n = pcm ? pcm.length : 0;
  if (n === 0) { x.metronome_core_set_slot(this.core, slot, 0, 0, 0, 0); return; }
  var p = x.malloc(n * 4);
  if (!p) throw new Error('metronome core: out of memory');
  new Float32Array(this.memory.buffer, p, n).set(pcm); // malloc may grow the memory, so take the view now
  x.metronome_core_set_slot(this.core, slot, p, n, 0, 0);
  x.free(p);
};

// Starts from beat 1 with a step table (metronome_core_start_pattern)
MetronomeEngine.prototype.start = function (cfg) {
  var x = this.x;
  var steps = cfg.steps || [];
  var p = steps.length ? x.malloc(steps.length * STEP_BYTES) : 0;
  if (steps.length && !p) throw new Error('metronome core: out of memory');
  var v = new DataView(this.memory.buffer);
  for (var i = 0; i < steps.length; i++) {
    var o = p + i * STEP_BYTES;
    v.setInt32(o, steps[i][0], true);
    v.setFloat64(o + 8, steps[i][1], true);
    v.setInt32(o + 16, steps[i][2], true);
    v.setFloat32(o + 20, steps[i][3], true);
  }
  x.metronome_core_start_pattern(this.core, cfg.bpm, cfg.beats, cfg.unit, cfg.patternBeats || cfg.beats, p, steps.length);
  if (p) x.free(p);
};

// The simple interface (first-beat accent + subdivision positions); used by the consistency test
MetronomeEngine.prototype.startLegacy = function (cfg) {
  var x = this.x;
  var subs = cfg.subdivision || [];
  var p = subs.length ? x.malloc(subs.length * 8) : 0;
  var v = new DataView(this.memory.buffer);
  for (var i = 0; i < subs.length; i++) v.setFloat64(p + i * 8, subs[i], true);
  x.metronome_core_start(this.core, cfg.bpm, cfg.beats, cfg.unit, cfg.accent ? 1 : 0, p, subs.length);
  if (p) x.free(p);
};

// Renders count frames (<= MAX_BLOCK) into out[offset...]; onBeat(frame in block, beat in measure)
MetronomeEngine.prototype.render = function (out, offset, count, onBeat) {
  var n = this.x.metronome_core_render(this.core, this.outPtr, count, this.offsetsPtr, this.indicesPtr, MAX_EVENTS);
  var buf = this.memory.buffer;
  if (buf !== this.viewBuf) { // old views are invalid once memory has grown; rebuild only then, so normal rendering creates no garbage
    this.viewBuf = buf;
    this.outView = new Float32Array(buf, this.outPtr, MAX_BLOCK);
    this.offsView = new Int32Array(buf, this.offsetsPtr, MAX_EVENTS);
    this.idxView = new Int32Array(buf, this.indicesPtr, MAX_EVENTS);
  }
  for (var k = 0; k < count; k++) out[offset + k] = this.outView[k];
  if (n > 0 && onBeat) {
    for (var i = 0; i < n; i++) onBeat(this.offsView[i], this.idxView[i]);
  }
};

class MetronomeProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    var self = this;
    self.engine = null;
    self.state = 'idle'; // idle | playing | fading
    self.session = 0; // id of the current start
    self.pending = null; // rhythm to start after the fade; null = stop after the fade
    self.fadeFrames = Math.max(1, Math.round(sampleRate * FADE_SECONDS));
    self.fadeLeft = 0;
    self.blockBase = 0; // audio timeline frame at which the part being rendered starts
    self.onBeat = function (off, index) {
      self.port.postMessage({ type: 'beat', id: self.session, frame: self.blockBase + off, index: index });
    };
    self.port.onmessage = function (e) { self.onMessage(e.data); };
    try {
      self.engine = new MetronomeEngine(options.processorOptions.wasm, sampleRate);
      self.port.postMessage({ type: 'ready' });
    } catch (err) {
      self.port.postMessage({ type: 'error', message: String((err && err.message) || err) });
    }
  }

  onMessage(m) {
    if (!this.engine || !m) return;
    try {
      if (m.type === 'sounds') {
        this.state = 'idle'; // loading sounds invalidates the voices still playing in the core, so stop at once without a fade
        this.pending = null;
        for (var i = 0; i < m.slots.length; i++) this.engine.setSlot(m.slots[i].slot, m.slots[i].pcm);
      } else if (m.type === 'start') {
        if (this.state === 'idle') {
          this.begin(m);
        } else {
          this.pending = m;
          if (this.state !== 'fading') { this.state = 'fading'; this.fadeLeft = this.fadeFrames; }
        }
      } else if (m.type === 'stop') {
        this.pending = null;
        if (this.state === 'playing') { this.state = 'fading'; this.fadeLeft = this.fadeFrames; }
      }
    } catch (err) {
      this.state = 'idle';
      this.port.postMessage({ type: 'error', message: String((err && err.message) || err) });
    }
  }

  begin(m) {
    this.engine.start(m);
    this.session = m.id;
    this.state = 'playing';
  }

  process(inputs, outputs) {
    var out = outputs[0] && outputs[0][0];
    if (!out || this.state === 'idle' || !this.engine) return true; // the output buffer is already all zeros
    var total = out.length;
    var playing = this.state === 'playing';
    for (var done = 0; done < total; done += MAX_BLOCK) {
      var n = Math.min(MAX_BLOCK, total - done);
      this.blockBase = currentFrame + done;
      // do not report beats during a fade: they are about to go silent
      this.engine.render(out, done, n, playing ? this.onBeat : null);
    }
    if (this.state === 'fading') {
      for (var i = 0; i < total; i++) {
        if (this.fadeLeft > 0) { out[i] *= this.fadeLeft / this.fadeFrames; this.fadeLeft--; } else out[i] = 0;
      }
      if (this.fadeLeft <= 0) {
        var next = this.pending;
        this.pending = null;
        this.state = 'idle';
        if (next) {
          try { this.begin(next); } catch (err) {
            this.port.postMessage({ type: 'error', message: String((err && err.message) || err) });
          }
        } else {
          this.port.postMessage({ type: 'stopped' });
        }
      }
    }
    for (var c = 1; c < outputs[0].length; c++) outputs[0][c].set(out);
    return true;
  }
}

registerProcessor('metronome', MetronomeProcessor);
