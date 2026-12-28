#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Long-run beat timing test of the metronome core: statistics. See the bench README.

Usage: python3 analyze.py <meta.jsonl> <raw dir> <result.tsv> [--compare <another raw dir>]

Each line of meta.jsonl is the JSON printed by a recorder (metronome_bench or wasm_bench.mjs). The raw
directory holds the matching <name>.beats.i64 / <name>.clicks.i64 (little-endian int64 frame numbers),
where <name> is <sample rate>_<bpm>_<subdivision>.

For every setup the recorded frames are compared with the ideal positions:
  beat k:  k * sample rate * 60 / bpm (frames, may be fractional; beat 0 is at frame 0)
  click j: j * sample rate * 60 / (bpm * clicks per beat), counting beats and subdivisions together
The numerators are computed with integers and divided once, so the statistics add no error of their own.
--compare: compares two raw directories byte by byte (e.g. native and wasm) and reports differences.
Uses only the Python standard library.
"""
import hashlib
import json
import os
import sys
from array import array


def load(path):
    a = array('q')
    with open(path, 'rb') as f:
        a.frombytes(f.read())
    if sys.byteorder != 'little':
        a.byteswap()
    return a


def stats(pos, rate, bpm, per):
    """pos: frame numbers; the ideal position of item j is j * rate * 60 / (bpm * per). Returns deviations in samples."""
    den = bpm * per
    step_num = rate * 60  # ideal interval = step_num / den
    n = len(pos)
    if n < 2:
        raise SystemExit('too few onsets')
    err_min = err_max = None
    iv_max = 0.0
    iv_sum = 0.0
    for j in range(n):
        e = (pos[j] * den - j * step_num) / den
        if err_min is None or e < err_min:
            err_min = e
        if err_max is None or e > err_max:
            err_max = e
        if j:
            d = abs(((pos[j] - pos[j - 1]) * den - step_num) / den)
            iv_sum += d
            if d > iv_max:
                iv_max = d
    final = (pos[-1] * den - (n - 1) * step_num) / den
    return {
        'n': n,
        'ideal': step_num / den,
        'iv_max': iv_max,
        'iv_mean': iv_sum / (n - 1),
        'err_min': err_min,
        'err_max': err_max,
        'final': final,
        'span_s': (pos[-1] - pos[0]) / rate,
    }


def ms(samples, rate):
    return samples / rate * 1000.0


def main():
    args = sys.argv[1:]
    compare = None
    if '--compare' in args:
        i = args.index('--compare')
        compare = args[i + 1]
        del args[i:i + 2]
    if len(args) != 3:
        raise SystemExit(__doc__)
    meta_path, raw, out_tsv = args
    metas = [json.loads(line) for line in open(meta_path, encoding='utf-8') if line.strip()]
    if not metas:
        raise SystemExit(f"{meta_path} is empty: the recorder wrote nothing")

    cols = ['rate', 'bpm', 'sub', 'hours', 'ideal_beat_samples', 'beats',
            'beat_interval_max_dev_samples', 'beat_interval_max_dev_ms', 'beat_interval_mean_abs_dev_samples',
            'beat_pos_err_min_samples', 'beat_pos_err_max_samples', 'beat_pos_max_abs_ms',
            'beat_final_drift_samples', 'beat_final_drift_ms',
            'clicks', 'ideal_click_samples', 'click_interval_max_dev_samples', 'click_interval_max_dev_ms',
            'click_interval_mean_abs_dev_samples', 'click_pos_err_min_samples', 'click_pos_err_max_samples',
            'click_pos_max_abs_ms', 'click_final_drift_samples', 'click_final_drift_ms',
            'beats_match_clicks', 'recorder_checks_ok', 'block', 'render_seconds', 'clicks_sha256_16']
    if compare:
        cols.append('identical_to_compare')
    rows = []
    bad = 0
    for m in metas:
        name = f"{m['rate']}_{m['bpm']}_{m['sub']}"
        rate, bpm, per = m['rate'], m['bpm'], m['per_beat']
        beats = load(os.path.join(raw, name + '.beats.i64'))
        clicks_path = os.path.join(raw, name + '.clicks.i64')
        clicks = load(clicks_path)
        b = stats(beats, rate, bpm, 1)
        c = stats(clicks, rate, bpm, per)
        match = list(clicks[::per]) == list(beats)
        digest = hashlib.sha256(open(clicks_path, 'rb').read() + open(os.path.join(raw, name + '.beats.i64'), 'rb').read()).hexdigest()[:16]
        row = {
            'rate': rate, 'bpm': bpm, 'sub': m['sub'], 'hours': f"{m['seconds'] / 3600:g}",
            'ideal_beat_samples': f"{b['ideal']:.6f}", 'beats': b['n'],
            'beat_interval_max_dev_samples': f"{b['iv_max']:.6f}", 'beat_interval_max_dev_ms': f"{ms(b['iv_max'], rate):.6f}",
            'beat_interval_mean_abs_dev_samples': f"{b['iv_mean']:.6f}",
            'beat_pos_err_min_samples': f"{b['err_min']:.6f}", 'beat_pos_err_max_samples': f"{b['err_max']:.6f}",
            'beat_pos_max_abs_ms': f"{ms(max(abs(b['err_min']), abs(b['err_max'])), rate):.6f}",
            'beat_final_drift_samples': f"{b['final']:.6f}", 'beat_final_drift_ms': f"{ms(b['final'], rate):.6f}",
            'clicks': c['n'], 'ideal_click_samples': f"{c['ideal']:.6f}",
            'click_interval_max_dev_samples': f"{c['iv_max']:.6f}", 'click_interval_max_dev_ms': f"{ms(c['iv_max'], rate):.6f}",
            'click_interval_mean_abs_dev_samples': f"{c['iv_mean']:.6f}",
            'click_pos_err_min_samples': f"{c['err_min']:.6f}", 'click_pos_err_max_samples': f"{c['err_max']:.6f}",
            'click_pos_max_abs_ms': f"{ms(max(abs(c['err_min']), abs(c['err_max'])), rate):.6f}",
            'click_final_drift_samples': f"{c['final']:.6f}", 'click_final_drift_ms': f"{ms(c['final'], rate):.6f}",
            'beats_match_clicks': 'yes' if match else 'NO',
            'recorder_checks_ok': 'yes' if m.get('checks_ok') else 'NO',
            'block': m.get('block', ''), 'render_seconds': m.get('render_seconds', ''),
            'clicks_sha256_16': digest,
        }
        if not match or not m.get('checks_ok'):
            bad += 1
        if compare:
            same = all(open(os.path.join(raw, name + ext), 'rb').read() == open(os.path.join(compare, name + ext), 'rb').read()
                       for ext in ('.beats.i64', '.clicks.i64'))
            row['identical_to_compare'] = 'yes' if same else 'NO'
            if not same:
                bad += 1
        rows.append(row)

    os.makedirs(os.path.dirname(os.path.abspath(out_tsv)), exist_ok=True)
    with open(out_tsv, 'w', encoding='utf-8') as f:
        f.write('\t'.join(cols) + '\n')
        for r in rows:
            f.write('\t'.join(str(r[k]) for k in cols) + '\n')

    # Console summary
    hdr = f"{'rate':>6} {'bpm':>4} {'sub':<10} {'hours':>5} {'beats':>7}  {'beat interval max dev':<27} {'beat position range':<20}  {'last beat':<25}  {'click interval max dev':<27}  {'last click':<16}"
    print(hdr)
    for r in rows:
        print(f"{r['rate']:>6} {r['bpm']:>4} {r['sub']:<10} {r['hours']:>5} {r['beats']:>7}  "
              f"{float(r['beat_interval_max_dev_samples']):.4f} samples {float(r['beat_interval_max_dev_ms']):.5f} ms  "
              f"[{float(r['beat_pos_err_min_samples']):+.4f}, {float(r['beat_pos_err_max_samples']):+.4f}]    "
              f"{float(r['beat_final_drift_samples']):+.4f} samples {float(r['beat_final_drift_ms']):+.5f} ms  "
              f"{float(r['click_interval_max_dev_samples']):.4f} samples {float(r['click_interval_max_dev_ms']):.5f} ms  "
              f"{float(r['click_final_drift_samples']):+.4f} samples"
              + ('' if r['beats_match_clicks'] == 'yes' and r['recorder_checks_ok'] == 'yes' else '  <-- CHECKS FAILED')
              + (f"  compare: {'identical' if r['identical_to_compare'] == 'yes' else 'DIFFERENT <--'}" if compare else ''))
    worst = max(rows, key=lambda r: float(r['click_interval_max_dev_samples']))
    worst_pos = max(rows, key=lambda r: max(abs(float(r['click_pos_err_min_samples'])), abs(float(r['click_pos_err_max_samples']))))
    print(f"\n{len(rows)} setups. Largest click interval deviation {float(worst['click_interval_max_dev_samples']):.4f} samples "
          f"({worst['rate']} Hz {worst['bpm']} BPM {worst['sub']}); "
          f"largest click position deviation  {max(abs(float(worst_pos['click_pos_err_min_samples'])), abs(float(worst_pos['click_pos_err_max_samples']))):.4f} samples "
          f"({worst_pos['rate']} Hz {worst_pos['bpm']} BPM {worst_pos['sub']}). Table: {out_tsv}")
    if bad:
        print(f"{bad} setups failed the checks", file=sys.stderr)
        sys.exit(1)


if __name__ == '__main__':
    main()
