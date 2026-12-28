#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Analyses a recording of a metronome: click start times, interval jitter, and drift against the nominal tempo.
See README.md for how to record.

Usage:
  python3 analyze_recording.py recording.wav --bpm 97 [--clicks-per-beat 1] [--channel auto|mix|0|1...]
                               [--start s] [--end s] [--segment 300] [--csv clicks.csv] [--json summary.json]

The recording: first-beat accent and subdivisions off (every click the same sound); mono or stereo WAV
(16 / 24 / 32-bit integer or 32-bit float). Requires Python 3.8+ and numpy. The file is read in blocks, so an
hour-long recording is not loaded into memory at once.

Method:
  1. Rough starts. First difference of the chosen channel (removes hum and DC), absolute value. Threshold = 30% of
     the typical peak of the seconds that contain sound. A sample above it, more than half a nominal interval after
     the previous one above it, starts a click.
  2. Sub-sample refinement. The first few dozen clicks are averaged into a template; each click is cross-correlated
     with it within 1 ms and the peak is interpolated with a parabola. All clicks sound the same, so relative times
     are accurate; a constant offset (where the template starts) affects no result.
  3. Numbering. Interval / median interval, rounded, gives the number of beats between clicks (a missed click shows
     up as 2 beats and is counted as missed).
  4. Statistics, all on the recorder's own clock:
     - Jitter: least-squares fit of time = a + b * number, where b is the actual mean interval. Residuals from the
       line and interval deviations from b describe the unevenness of the metronome plus the playback chain, the
       acoustic path and this detection. The two devices' clocks differ by a constant few to tens of ppm; that only
       changes b and is not counted as jitter.
     - Drift against nominal: how many ppm b differs from sample rate * 60 / bpm, and the sum over the recording.
       It mixes the metronome's own tempo error, the playback clock and the recorder clock, which cannot be told
       apart without a third accurate clock. A constant offset is normal; a change or a step between segments
       means something happened in the playback chain.
     - Segments: ppm and mean residual for every --segment seconds.
     - Outliers: intervals off by more than max(0.5 ms, 8 standard deviations), with time and size.
"""
import argparse
import json
import math
import struct
import sys

try:
    import numpy as np
except ImportError:  # pragma: no cover
    sys.exit('numpy is required: pip3 install numpy')


# ── Read WAV ─────────────────────────────────────────────────────────────────

class Wav:
    def __init__(self, path):
        self.f = open(path, 'rb')
        head = self.f.read(12)
        if len(head) < 12 or head[:4] != b'RIFF' or head[8:12] != b'WAVE':
            sys.exit(f'{path}: not a RIFF/WAVE file')
        fmt = None
        while True:
            h = self.f.read(8)
            if len(h) < 8:
                sys.exit(f'{path}: no data chunk')
            cid, size = h[:4], struct.unpack('<I', h[4:])[0]
            if cid == b'fmt ':
                raw = self.f.read(size + (size & 1))
                tag, ch, rate, _, align, bits = struct.unpack('<HHIIHH', raw[:16])
                if tag == 0xFFFE and len(raw) >= 26:  # WAVE_FORMAT_EXTENSIBLE: the first two bytes of the subformat GUID are the format tag
                    tag = struct.unpack('<H', raw[24:26])[0]
                fmt = (tag, ch, rate, align, bits)
            elif cid == b'data':
                if fmt is None:
                    sys.exit(f'{path}: data comes before fmt')
                self.data_off = self.f.tell()
                self.data_size = size
                break
            else:
                self.f.seek(size + (size & 1), 1)
        tag, self.channels, self.rate, self.align, self.bits = fmt
        if tag == 1 and self.bits in (16, 24, 32):
            self.kind = 'int'
        elif tag == 3 and self.bits == 32:
            self.kind = 'float'
        else:
            sys.exit(f'{path}: unsupported format (tag {tag}, {self.bits} bits); save as 16/24-bit integer or 32-bit float WAV')
        # An interrupted recording may have a data size of 0 or beyond the file; use the real file length
        self.f.seek(0, 2)
        avail = self.f.tell() - self.data_off
        if self.data_size == 0 or self.data_size > avail:
            self.data_size = avail
        self.frames = self.data_size // self.align

    def read(self, start, n):
        """Reads frames [start, start+n) as float64 (n, channels); zeros outside the file."""
        out = np.zeros((n, self.channels))
        s0, s1 = max(0, start), min(self.frames, start + n)
        if s1 <= s0:
            return out
        self.f.seek(self.data_off + s0 * self.align)
        raw = self.f.read((s1 - s0) * self.align)
        m = len(raw) // self.align
        if self.kind == 'float':
            x = np.frombuffer(raw[:m * self.align], dtype='<f4').astype(np.float64)
        elif self.bits == 16:
            x = np.frombuffer(raw[:m * self.align], dtype='<i2') / 32768.0
        elif self.bits == 32:
            x = np.frombuffer(raw[:m * self.align], dtype='<i4') / 2147483648.0
        else:  # 24-bit
            b = np.frombuffer(raw[:m * self.align], dtype=np.uint8).reshape(-1, 3).astype(np.int32)
            v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
            v = np.where(v >= 1 << 23, v - (1 << 24), v)
            x = v / 8388608.0
        out[s0 - start:s0 - start + m] = x.reshape(m, self.channels)
        return out


def pick(x, channel):
    """(n, ch) -> the chosen channel (1-D)"""
    if channel == 'mix':
        return x.mean(axis=1)
    return x[:, channel]


# ── Detection ───────────────────────────────────────────────────────────────────

def levels(w, s0, s1):
    """One block per second: peak and median of the first difference per channel (signal and noise estimates)."""
    blk = w.rate
    peaks, meds = [], []
    for start in range(s0, s1, blk):
        n = min(blk, s1 - start)
        if n < 16:
            break
        d = np.abs(np.diff(w.read(start, n), axis=0))
        peaks.append(d.max(axis=0))
        meds.append(np.median(d, axis=0))
    return np.array(peaks), np.array(meds)


def coarse_onsets(w, ch, s0, s1, thr, refractory):
    """A sample above the threshold, more than `refractory` frames after the previous one -> rough start (integer frame)."""
    onsets = []
    last = -10 ** 18
    blk = w.rate * 10
    for start in range(s0, s1, blk):
        n = min(blk, s1 - start)
        x = pick(w.read(start - 1, n + 1), ch)
        y = np.abs(np.diff(x))
        idx = np.flatnonzero(y > thr) + start
        if idx.size == 0:
            continue
        prev = np.concatenate(([last], idx[:-1]))
        onsets.extend(idx[idx - prev > refractory].tolist())
        last = idx[-1]
    return onsets


def refine(w, ch, onsets, pre, length, search):
    """Template cross-correlation + parabolic interpolation. Returns start (float frames) and normalised peak height per click."""
    def seg(on, extra):
        x = pick(w.read(on - pre - extra - 1, length + 2 * extra + 1), ch)
        return np.diff(x)

    def build(times):
        segs = [seg(int(round(t)), 0) for t in times]
        return np.mean(segs, axis=0)

    def run(tmpl):
        tn = tmpl / (np.linalg.norm(tmpl) + 1e-30)
        out, quality = [], []
        for on in onsets:
            s = seg(on, search)
            c = np.correlate(s, tn, mode='valid')  # length 2 * search + 1; index l means a start at on - search + l
            l = int(np.argmax(c))
            frac = 0.0
            if 0 < l < len(c) - 1:
                a, b, d = c[l - 1], c[l], c[l + 1]
                den = a - 2 * b + d
                if den != 0:
                    frac = 0.5 * (a - d) / den
            out.append(on - search + l + frac)
            energy = np.linalg.norm(s[l:l + len(tn)]) + 1e-30
            quality.append(float(c[l] / energy))
        return np.array(out), np.array(quality)

    first = onsets[:32]
    tmpl = build(first)
    t, q = run(tmpl)
    # rebuild the template from the refined positions and run once more (cleaner template)
    tmpl = build(t[:min(len(t), 256)])
    t, q = run(tmpl)
    return t, q


# ── Statistics ───────────────────────────────────────────────────────────────────

def linfit(k, t):
    k = np.asarray(k, dtype=np.float64)
    km, tm = k.mean(), t.mean()
    b = np.sum((k - km) * (t - tm)) / np.sum((k - km) ** 2)
    a = tm - b * km
    return a, b


def fmt_time(sec):
    return f'{int(sec // 60):d}:{sec % 60:06.3f}'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('wav')
    ap.add_argument('--bpm', type=float, required=True, help='tempo set on the metronome (quarter note = one beat)')
    ap.add_argument('--clicks-per-beat', type=int, default=1, help='clicks per beat (when subdivisions are on; better to test with them off)')
    ap.add_argument('--channel', default='auto', help='auto (default: the channel with the better signal-to-noise ratio) / mix / 0 / 1 ...')
    ap.add_argument('--start', type=float, default=0.0, help='start the analysis at this second (to skip handling noise)')
    ap.add_argument('--end', type=float, default=0.0, help='end the analysis at this second; 0 = end of file')
    ap.add_argument('--segment', type=float, default=300.0, help='segment length in seconds')
    ap.add_argument('--threshold', type=float, default=0.3, help='threshold as a fraction of the typical peak (default 0.3)')
    ap.add_argument('--csv', help='write time, interval and residual of every click to this CSV')
    ap.add_argument('--json', help='write the summary as JSON (used by the self-test)')
    args = ap.parse_args()

    w = Wav(args.wav)
    fs = w.rate
    s0 = int(args.start * fs)
    s1 = w.frames if args.end <= 0 else min(w.frames, int(args.end * fs))
    nominal = fs * 60.0 / args.bpm / args.clicks_per_beat  # nominal interval (recorder samples)
    if s1 - s0 < nominal * 10:
        sys.exit('recording too short (fewer than 10 clicks)')

    peaks, meds = levels(w, s0, s1)
    if args.channel == 'auto':
        snr = np.percentile(peaks, 75, axis=0) / (np.median(meds, axis=0) + 1e-12)
        ch = int(np.argmax(snr))
        peak, noise = np.percentile(peaks[:, ch], 75), np.median(meds[:, ch])
    elif args.channel == 'mix':
        ch = 'mix'
        peak, noise = np.percentile(peaks.max(axis=1), 75), np.median(meds.mean(axis=1))
    else:
        ch = int(args.channel)
        peak, noise = np.percentile(peaks[:, ch], 75), np.median(meds[:, ch])
    thr = args.threshold * peak
    warn = []
    if thr < 5 * noise:
        warn.append(f'low signal-to-noise ratio: the threshold is only {thr / max(noise, 1e-12):.1f} times the noise floor, false detections are possible. Use a quieter room, move closer, or record over a cable.')

    refractory = int(nominal * 0.5)
    onsets = coarse_onsets(w, ch, s0, s1, thr, refractory)
    if len(onsets) < 10:
        sys.exit(f'found only {len(onsets)} clicks: check the tempo and the channel, or adjust --threshold')
    pre = max(8, int(0.001 * fs))
    length = int(min(0.010 * fs, nominal * 0.4))
    search = max(4, int(0.001 * fs))
    t, quality = refine(w, ch, onsets, pre, length, search)

    # numbering (a missed click -> an interval about twice as long)
    d = np.diff(t)
    med = float(np.median(d))
    steps = np.maximum(1, np.rint(d / med)).astype(np.int64)
    off_grid = np.abs(d / med - steps) > 0.25
    k = np.concatenate(([0], np.cumsum(steps)))
    missed = int(np.sum(steps - 1))

    a, b = linfit(k, t)
    resid = t - (a + b * k)
    single = steps == 1
    iv_dev = d[single] - b  # neighbouring intervals relative to the actual mean
    iv_std = float(np.std(iv_dev))
    ms = 1000.0 / fs
    ppm = (b / nominal - 1.0) * 1e6
    span_beats = int(k[-1])
    drift_fit_ms = (b - nominal) * span_beats * ms
    drift_end_ms = ((t[-1] - t[0]) - span_beats * nominal) * ms

    lim = max(0.0005 * fs, 8 * iv_std)
    bad_idx = np.flatnonzero(single & (np.abs(d - b) > lim))

    seg_rows = []
    seg_len = args.segment * fs
    seg_id = np.floor((t - t[0]) / seg_len).astype(np.int64)
    for sid in range(int(seg_id.max()) + 1):
        m = seg_id == sid
        if m.sum() < 3:
            continue
        sa, sb = linfit(k[m], t[m])
        seg_rows.append({
            'from_s': float((t[m][0] - 0) / fs), 'clicks': int(m.sum()),
            'ppm': float((sb / nominal - 1) * 1e6),
            'mean_resid_ms': float(resid[m].mean() * ms),
            'resid_std_ms': float(resid[m].std() * ms),
        })

    summary = {
        'file': args.wav, 'rate': fs, 'channels': w.channels, 'channel_used': ch, 'bpm': args.bpm,
        'clicks_per_beat': args.clicks_per_beat, 'analysed_s': (s1 - s0) / fs,
        'detected': len(t), 'missed': missed, 'off_grid_intervals': int(off_grid.sum()),
        'expected_by_span': span_beats + 1,
        'nominal_interval_samples': nominal, 'mean_interval_samples': float(b),
        'jitter_interval_std_ms': iv_std * ms, 'jitter_interval_max_abs_ms': float(np.max(np.abs(iv_dev)) * ms),
        'jitter_resid_std_ms': float(np.std(resid) * ms), 'jitter_resid_max_abs_ms': float(np.max(np.abs(resid)) * ms),
        'jitter_resid_p2p_ms': float((resid.max() - resid.min()) * ms),
        'interval_mean_ms': float(b * ms), 'interval_nominal_ms': nominal * ms,
        'ppm_vs_nominal': float(ppm), 'drift_vs_nominal_fit_ms': float(drift_fit_ms),
        'drift_vs_nominal_endpoints_ms': float(drift_end_ms),
        'outlier_intervals': [{'at': fmt_time(t[i + 1] / fs), 'dev_ms': float((d[i] - b) * ms)} for i in bad_idx[:50]],
        'outlier_count': int(bad_idx.size), 'outlier_limit_ms': lim * ms,
        'match_quality_min': float(quality.min()), 'threshold': float(thr), 'noise': float(noise), 'peak': float(peak),
        'segments': seg_rows, 'warnings': warn,
    }

    p = print
    p(f'File: {args.wav} ({fs} Hz, {w.channels} channels, using {"the mix" if ch == "mix" else f"channel {ch}"}), analysed {fmt_time(s0 / fs)}–{fmt_time(s1 / fs)}')
    p(f'Nominal: {args.bpm:g} BPM x {args.clicks_per_beat} click(s) per beat -> interval {nominal:.3f} samples ({nominal * ms:.4f} ms)')
    p(f'Detected {len(t)} clicks; missed (inferred from the intervals) {missed}; intervals off the beat grid {int(off_grid.sum())}; '
      f'lowest similarity to the template {quality.min():.3f} (1 = identical; well below 0.9, check whether those are noise)')
    p('')
    p('1. Jitter (relative to the mean interval of this recording; a constant clock offset between the two devices is absorbed by the fit)')
    p(f'   Intervals: standard deviation {iv_std * ms:.4f} ms, largest deviation {np.max(np.abs(iv_dev)) * ms:.4f} ms')
    p(f'   Clicks relative to the fitted line: standard deviation {np.std(resid) * ms:.4f} ms, largest {np.max(np.abs(resid)) * ms:.4f} ms, peak to peak {(resid.max() - resid.min()) * ms:.4f} ms')
    p('2. Against the nominal tempo (metronome + playback clock + recorder clock combined; they cannot be separated)')
    p(f'   Mean interval {b * ms:.5f} ms, {abs(ppm):.1f} ppm {"longer" if ppm > 0 else "shorter"} than nominal; '
      f'{drift_fit_ms:+.2f} ms over {span_beats} beats (from the first and last click: {drift_end_ms:+.2f} ms)')
    p('   For reference: device clocks are usually within a few tens of ppm. If this is constant across segments, it is a clock offset, not metronome drift.')
    p(f'3. Segments ({args.segment:g} s each): start / clicks / ppm / mean residual / residual standard deviation (ms)')
    for r in seg_rows:
        p(f'   {fmt_time(r["from_s"]):>10}  {r["clicks"]:>5}  {r["ppm"]:+8.1f}  {r["mean_resid_ms"]:+8.4f}  {r["resid_std_ms"]:.4f}')
    p(f'4. Outlier intervals (off by more than {lim * ms:.3f} ms): {bad_idx.size}')
    for i in bad_idx[:20]:
        p(f'   {fmt_time(t[i + 1] / fs)}  {(d[i] - b) * ms:+.3f} ms')
    for x in warn:
        p('Note: ' + x)

    if args.csv:
        with open(args.csv, 'w', encoding='utf-8') as f:
            f.write('index,beat_number,time_s,interval_ms,residual_ms,match_quality\n')
            for i in range(len(t)):
                iv = '' if i == 0 else f'{d[i - 1] * ms:.5f}'
                f.write(f'{i},{k[i]},{t[i] / fs:.7f},{iv},{resid[i] * ms:.5f},{quality[i]:.4f}\n')
    if args.json:
        with open(args.json, 'w', encoding='utf-8') as f:
            json.dump(summary, f, ensure_ascii=False, indent=1)
        # the self-test compares click by click: also save the starts (float frames)
        np.save(args.json + '.onsets.npy', t)


if __name__ == '__main__':
    main()
