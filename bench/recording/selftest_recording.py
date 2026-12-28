#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Self-test of analyze_recording.py on waveforms with known answers. Called by selftest-recording.sh.

Usage: python3 selftest_recording.py <metronome_bench binary> <sound directory> <work directory> [<result.json>]

1. Renders metronome WAVs with real sounds from the core (metronome_bench --wav) together with the frame of
   every beat as reported by the core (the known answer).
2. Turns them into simulated recordings: another sample rate, a known clock offset (ppm), leading silence, lower
   volume, white noise and 50 Hz hum, 16-bit stereo with the clicks in one channel only (to test the automatic
   channel choice). One case also removes 3 clicks and inserts a 5 ms jump. Resampling is linear
   (numpy.interp), not band-limited; the detection error includes that distortion.
3. Runs analyze_recording.py and compares every detected click with the known answer:
   detection error = detected time - expected time on the recorder clock, minus a constant (where the template
   starts), as standard deviation and maximum. Also checks reported ppm, misses and outliers.
Requires numpy.
"""
import json
import os
import subprocess
import sys
import wave
from array import array

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))


def render(bench, sounds, work, name, rate, bpm, seconds):
    wav = os.path.join(work, name + '.src.wav')
    prefix = os.path.join(work, name + '.truth')
    subprocess.run([bench, '--wav', wav, '--sound-dir', sounds, '--rate', str(rate), '--bpm', str(bpm),
                    '--seconds', str(seconds), '--out', prefix], check=True, stdout=subprocess.DEVNULL)
    truth = array('q')
    with open(prefix + '.beats.i64', 'rb') as f:
        truth.frombytes(f.read())
    return wav, np.array(truth, dtype=np.float64)


def simulate(src_wav, out_wav, src_rate, rec_rate, ppm, lead_s, gain, noise_db, hum_db, drop=(), jump_at_beat=None,
             jump_ms=0.0, truth=None, seed=1):
    """Writes a simulated recording. Returns the expected position of every beat in it (float frames; nan for removed beats)."""
    with wave.open(src_wav, 'rb') as w:
        assert w.getframerate() == src_rate and w.getsampwidth() == 2 and w.getnchannels() == 1
        n_src = w.getnframes()
    src = np.memmap(src_wav, dtype='<i2', mode='r', offset=44, shape=(n_src,))
    src = np.array(src, dtype=np.float32) / 32768.0
    for k in drop:  # remove this click: clear from its start to just before the next beat
        a, b = int(truth[k]), int(truth[k + 1]) - 1
        src[a:b] = 0.0
    r = rec_rate / src_rate * (1 + ppm * 1e-6)  # recorder samples per playback sample
    lead = lead_s * rec_rate
    jump = jump_ms * 1e-3 * rec_rate
    # put the jump halfway between two beats, so no click is cut
    j_cut = None
    if jump_at_beat is not None:
        j_cut = lead + (truth[jump_at_beat - 1] + truth[jump_at_beat]) / 2 * r
    n_out = int(lead + n_src * r + jump + rec_rate)  # one more second at the end
    rng = np.random.default_rng(seed)
    noise_amp = 10 ** (noise_db / 20)
    hum_amp = 10 ** (hum_db / 20)
    with wave.open(out_wav, 'wb') as o:
        o.setnchannels(2)
        o.setsampwidth(2)
        o.setframerate(rec_rate)
        chunk = 1 << 20
        for j0 in range(0, n_out, chunk):
            j = np.arange(j0, min(n_out, j0 + chunk), dtype=np.float64)
            shift = np.where(j >= j_cut, jump, 0.0) if j_cut is not None else 0.0
            x = (j - lead - shift) / r
            sig = np.interp(x, np.arange(n_src, dtype=np.float64), src, left=0.0, right=0.0)
            hum = hum_amp * np.sin(2 * np.pi * 50.0 * j / rec_rate)
            ch0 = gain * sig + noise_amp * rng.standard_normal(j.size) + hum
            ch1 = 2 * noise_amp * rng.standard_normal(j.size) + hum  # the other channel: only louder noise
            st = np.stack([ch0, ch1], axis=1)
            st = np.clip(np.rint(st * 32767), -32768, 32767).astype('<i2')
            o.writeframes(st.tobytes())
    expect = lead + truth * r
    if j_cut is not None:
        expect = np.where(expect >= j_cut, expect + jump, expect)
    expect = expect.copy()
    for k in drop:
        expect[k] = np.nan
    return expect


def analyze(wav, bpm, work, name):
    js = os.path.join(work, name + '.json')
    out = subprocess.run([sys.executable, os.path.join(HERE, 'analyze_recording.py'), wav, '--bpm', str(bpm), '--json', js],
                         check=True, capture_output=True, text=True).stdout
    with open(js, encoding='utf-8') as f:
        s = json.load(f)
    return s, np.load(js + '.onsets.npy'), out


def compare(onsets, expect, rate):
    """Pairs each expected click with the nearest detected one; errors after removing a constant offset."""
    e = expect[~np.isnan(expect)]
    e = e[(e > onsets[0] - rate * 0.1) & (e < onsets[-1] + rate * 0.1)]
    idx = np.searchsorted(onsets, e)
    idx = np.clip(idx, 1, len(onsets) - 1)
    left, right = onsets[idx - 1], onsets[idx]
    near = np.where(np.abs(e - left) < np.abs(e - right), left, right)
    diff = near - e
    off = np.median(diff)
    err = diff - off
    unmatched = int(np.sum(np.abs(err) > rate * 0.002))
    return {'pairs': int(e.size), 'detected': int(onsets.size), 'unmatched': unmatched,
            'err_std_samples': float(np.std(err)), 'err_max_abs_samples': float(np.max(np.abs(err))),
            'err_std_us': float(np.std(err) / rate * 1e6), 'err_max_abs_us': float(np.max(np.abs(err)) / rate * 1e6)}


def truth_jitter(truth, rate):
    k = np.arange(truth.size, dtype=np.float64)
    b, a = np.polyfit(k, truth, 1)
    res = truth - (a + b * k)
    return b, float(np.std(res) / rate * 1e3), float(np.max(np.abs(res)) / rate * 1e3)


def main():
    bench, sounds, work = sys.argv[1:4]
    result = sys.argv[4] if len(sys.argv) > 4 else os.path.join(HERE, 'results', 'recording-selftest.json')
    os.makedirs(work, exist_ok=True)
    cases = [
        # name, core rate, bpm, seconds, recording rate, clock offset ppm, removed clicks, jump before beat, jump ms
        ('A_direct_97bpm_20min', 44100, 97, 1200, None, 0.0, (), None, 0.0),
        ('B_rec48k_+80ppm_97bpm_60min', 44100, 97, 3600, 48000, 80.0, (), None, 0.0),
        ('C_rec44k_-150ppm_133bpm_10min_faults', 44100, 133, 600, 44100, -150.0, (100, 101, 700), 532, 5.0),
    ]
    results = []
    ok = True
    for name, rate, bpm, secs, rec_rate, ppm, drop, jump_beat, jump_ms in cases:
        src, truth = render(bench, sounds, work, name, rate, bpm, secs)
        if rec_rate is None:
            wav, rec_rate, expect = src, rate, truth.copy()
        else:
            wav = os.path.join(work, name + '.rec.wav')
            expect = simulate(src, wav, rate, rec_rate, ppm, lead_s=1.5, gain=0.25, noise_db=-60, hum_db=-50,
                              drop=drop, jump_at_beat=jump_beat, jump_ms=jump_ms, truth=truth)
        s, onsets, text = analyze(wav, bpm, work, name)
        cmp = compare(onsets, expect, rec_rate)
        b_truth, jit_std_ms, jit_max_ms = truth_jitter(truth, rate)
        kernel_ppm = (b_truth / (rate * 60.0 / bpm) - 1) * 1e6
        expect_ppm = (1 + kernel_ppm * 1e-6) * (1 + ppm * 1e-6) * 1e6 - 1e6
        row = {'case': name, 'kernel_rate': rate, 'rec_rate': rec_rate, 'bpm': bpm, 'seconds': secs,
               'sim_ppm': ppm, 'expect_ppm': expect_ppm, 'reported_ppm': s['ppm_vs_nominal'],
               'truth_resid_std_ms': jit_std_ms, 'reported_resid_std_ms': s['jitter_resid_std_ms'],
               'reported_interval_std_ms': s['jitter_interval_std_ms'], 'reported_interval_max_ms': s['jitter_interval_max_abs_ms'],
               'channel_used': s['channel_used'], 'missed': s['missed'], 'expect_missed': len(drop),
               'outliers': s['outlier_intervals'][:5], 'outlier_count': s['outlier_count'], **cmp}
        results.append(row)
        print(f'== {name}')
        print(text)
        print('   against the known answer: ' + json.dumps(cmp, ensure_ascii=False))
        print(f'   ppm: expected {expect_ppm:+.3f}, reported {s["ppm_vs_nominal"]:+.3f}')
        # Verdict (in the case with a jump, the jump itself inflates the residuals, so only misses and outliers count)
        checks = [cmp['unmatched'] == 0, s['missed'] == len(drop), cmp['err_max_abs_samples'] < 0.5]
        if jump_beat is None:
            checks += [abs(s['ppm_vs_nominal'] - expect_ppm) < 0.5, s['outlier_count'] == 0]
        else:
            checks += [s['outlier_count'] >= 1,
                       any(abs(o['dev_ms'] - jump_ms) < 0.2 for o in s['outlier_intervals'])]
        if s['channel_used'] != 0:
            checks.append(False)
        row['pass'] = all(checks)
        ok = ok and row['pass']
        print('   PASS' if row['pass'] else f'   FAIL: {checks}')
    with open(result, 'w', encoding='utf-8') as f:
        json.dump(results, f, ensure_ascii=False, indent=1)
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
