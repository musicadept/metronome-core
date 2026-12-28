#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Checks the results of run.sh against fixed limits. Exits with an error if anything is off or missing.

Usage: python3 verify.py <run directory printed by run.sh> [--hours 8]

run.sh and analyze.py mostly compare the two builds with each other; if both were wrong in the same way, that would not show.
This script recomputes the deviations from the recorded frame numbers and requires:
  - all 60 setups in both builds, with the expected number of beats and clicks;
  - every beat within 1 sample of its ideal position;
  - every click, subdivisions included, within 1.3 samples;
  - the same frame numbers in the native and the WebAssembly build;
  - with --hours 8 also the three 24-hour runs, the published totals, and the published tables and checksums in results/.
Uses only the Python standard library.
"""
import argparse
import csv
import hashlib
import os
import sys
from array import array

MAX_BEAT = 1.0      # samples
MAX_CLICK = 1.3     # samples
RATES = (44100, 48000)
BPMS = (30, 60, 71, 97, 120, 133, 157, 200, 233, 300)
SUBS = {'none': 1, 'triplets': 3, 'sixteenths': 4}  # clicks per beat
SETUPS = [(r, b, s) for r in RATES for b in BPMS for s in SUBS]
SETUPS_24H = [(44100, 97, 'none'), (48000, 133, 'none'), (44100, 233, 'sixteenths')]
TOTAL_BEATS_8H = 4034892
TOTAL_CLICKS_8H = 10759692
PUBLISHED = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'results')

problems = []


def check(ok, text):
    if not ok:
        problems.append(text)
    return ok


def read_frames(path):
    if not check(os.path.isfile(path), f'missing: {path}'):
        return None
    a = array('q')
    with open(path, 'rb') as f:
        a.frombytes(f.read())
    if sys.byteorder != 'little':
        a.byteswap()
    return a


def deviation(frames, rate, clicks_per_minute):
    """Smallest and largest deviation from j * rate * 60 / clicks_per_minute, in samples. Integer arithmetic up to the last division."""
    step = rate * 60
    lo = hi = 0
    for j, x in enumerate(frames):
        e = x * clicks_per_minute - j * step
        if e < lo:
            lo = e
        elif e > hi:
            hi = e
    return lo / clicks_per_minute, hi / clicks_per_minute


def check_run(raw, setups, seconds):
    """Checks one directory of frame lists. Returns totals and the largest deviations."""
    total = {'setups': 0, 'beats': 0, 'clicks': 0, 'beat': 0.0, 'click': 0.0}
    for rate, bpm, sub in setups:
        per = SUBS[sub]
        name = f'{rate}_{bpm}_{sub}'
        where = f'{os.path.basename(raw)}/{name}'
        beats = read_frames(os.path.join(raw, name + '.beats.i64'))
        clicks = read_frames(os.path.join(raw, name + '.clicks.i64'))
        if beats is None or clicks is None:
            continue
        # Beats start at 0, T, 2T ...; a beat due exactly at the end may land one sample earlier and still be inside.
        n = -(-seconds * bpm // 60)
        check(len(beats) in (n, n + 1), f'{where}: {len(beats)} beats, expected {n} or {n + 1}')
        check(-(-len(clicks) // per) == len(beats), f'{where}: {len(clicks)} clicks do not fit {len(beats)} beats')
        check(clicks[::per] == beats, f'{where}: beats reported by the engine are not the beats in the waveform')
        lo, hi = deviation(beats, rate, bpm)
        worst_beat = max(-lo, hi)
        check(worst_beat <= MAX_BEAT, f'{where}: a beat is {worst_beat:.6f} samples off, limit {MAX_BEAT}')
        lo, hi = deviation(clicks, rate, bpm * per)
        worst_click = max(-lo, hi)
        check(worst_click <= MAX_CLICK, f'{where}: a click is {worst_click:.6f} samples off, limit {MAX_CLICK}')
        total['setups'] += 1
        total['beats'] += len(beats)
        total['clicks'] += len(clicks)
        total['beat'] = max(total['beat'], worst_beat)
        total['click'] = max(total['click'], worst_click)
    check(total['setups'] == len(setups), f"{os.path.basename(raw)}: {total['setups']} of {len(setups)} setups present")
    print(f"{os.path.basename(raw)}: {total['setups']} setups, {total['beats']} beats, {total['clicks']} clicks; "
          f"largest deviation: beats {total['beat']:.6f} samples, all clicks {total['click']:.6f} samples")
    return total


def table(path):
    """A result table without render_seconds, which depends on the machine."""
    if not check(os.path.isfile(path), f'missing: {path}'):
        return None
    with open(path, encoding='utf-8', newline='') as f:
        return [{k: v for k, v in row.items() if k != 'render_seconds'} for row in csv.DictReader(f, delimiter='\t')]


def check_table(path, setups, builds_compared):
    rows = table(path)
    if rows is None:
        return
    check([(int(r['rate']), int(r['bpm']), r['sub']) for r in rows] == list(setups), f'{path}: not the expected setups')
    for r in rows:
        name = f"{os.path.basename(path)} {r['rate']}/{r['bpm']}/{r['sub']}"
        check(r['recorder_checks_ok'] == 'yes', f'{name}: the recorder reported a problem')
        if builds_compared:
            check(r['identical_to_compare'] == 'yes', f'{name}: differs from the native build')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out')
    ap.add_argument('--hours', default='8')
    args = ap.parse_args()
    seconds = int(float(args.hours) * 3600)
    full = args.hours == '8'
    raw = os.path.join(args.out, 'raw')
    native_dir, wasm_dir = os.path.join(raw, f'native-{args.hours}h'), os.path.join(raw, f'wasm-{args.hours}h')

    native = check_run(native_dir, SETUPS, seconds)
    wasm = check_run(wasm_dir, SETUPS, seconds)
    same = 0
    for rate, bpm, sub in SETUPS:
        a, b = [], []
        for d, files in ((native_dir, a), (wasm_dir, b)):
            for kind in ('beats', 'clicks'):
                p = os.path.join(d, f'{rate}_{bpm}_{sub}.{kind}.i64')
                files.append(open(p, 'rb').read() if os.path.isfile(p) else None)
        same += check(None not in a and a == b, f'{rate}/{bpm}/{sub}: native and WebAssembly frame numbers differ')
    print(f'native and WebAssembly frame numbers identical: {same} of {len(SETUPS)} setups')
    check_table(os.path.join(args.out, 'native.tsv'), SETUPS, False)
    check_table(os.path.join(args.out, 'wasm.tsv'), SETUPS, True)

    if full:
        for name, t in (('native', native), ('WebAssembly', wasm)):
            check(t['beats'] == TOTAL_BEATS_8H, f"{name}: {t['beats']} beats, expected {TOTAL_BEATS_8H}")
            check(t['clicks'] == TOTAL_CLICKS_8H, f"{name}: {t['clicks']} clicks, expected {TOTAL_CLICKS_8H}")
        check_run(os.path.join(raw, 'native-24h'), SETUPS_24H, 24 * 3600)
        check_table(os.path.join(args.out, 'native-24h-spot.tsv'), SETUPS_24H, False)
        for mine, theirs in (('native.tsv', 'native-8h.tsv'), ('wasm.tsv', 'wasm-8h.tsv'), ('native-24h-spot.tsv', 'native-24h-spot.tsv')):
            a, b = table(os.path.join(args.out, mine)), table(os.path.join(PUBLISHED, theirs))
            if check(a is not None and a == b, f'{mine} differs from the published results/{theirs}'):
                print(f'{mine}: same as the published results/{theirs} (render_seconds ignored)')
        sums = os.path.join(PUBLISHED, 'SHA256SUMS')
        if check(os.path.isfile(sums), f'missing: {sums}'):
            lines = [line.split() for line in open(sums, encoding='utf-8') if line.strip()]
            check(len(lines) == 2 * (2 * len(SETUPS) + len(SETUPS_24H)), f'SHA256SUMS lists {len(lines)} files')
            good = 0
            for digest, name in lines:
                p = os.path.join(raw, name)
                good += check(os.path.isfile(p) and hashlib.sha256(open(p, 'rb').read()).hexdigest() == digest, f'{name}: checksum differs from the published one')
            print(f'published checksums: {good} of {len(lines)} files match')

    if problems:
        for p in problems[:40]:
            print('FAIL ' + p, file=sys.stderr)
        sys.exit(f'{len(problems)} problem(s)')
    print('all checks passed')


if __name__ == '__main__':
    main()
