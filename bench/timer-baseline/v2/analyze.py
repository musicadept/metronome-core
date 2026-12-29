#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""python3 analyze.py <directory with the JSON records> <result directory>
python3 analyze.py --spread <directory with the JSON records>      cells whose runs differ a lot, one "impl bpm scene" per line

Standard library only. The same code handles all methods; nothing below depends on which one it is looking at.
Writes runs.tsv (one line per run), summary.md (one line per cell, all its runs) and beat-deviation.csv (every beat of
the median run of each cell). Columns and definitions are explained in README.md.
"""
import csv, glob, json, math, os, statistics as st, sys

SCENES = ["idle", "busy", "background"]


def measure(d):
    sr, bpm = d["sampleRate"], d["bpm"]
    step = sr * 60 / bpm                       # ideal beat length (samples)
    n = math.floor(d["seconds"] * bpm / 60 + 1e-9)   # beats that belong to the measurement
    ms = 1000 / sr
    clicks = [c for c in d["clicks"] if c[0] >= d["mark"]]
    first = clicks[0][0] if clicks else 0
    beats, k, prev, extra = {}, 0, None, 0     # beat number -> frame
    for frame, _, _ in clicks:
        if prev is not None:
            gap = round((frame - prev) / step)  # beats since the previous click; more than 1 = beats lost in between
            extra += gap == 0
            k += gap
        if k < n:
            beats.setdefault(k, frame)
        prev = frame
    dev = {k: (f - first - k * step) * ms for k, f in beats.items()}   # against first click + k beats; negative = early
    ks = sorted(beats)
    pairs = list(zip(ks, ks[1:]))
    iv = [(beats[b] - beats[a] - (b - a) * step) * ms for a, b in pairs]      # interval error; lost beats are not in here
    raw = [(beats[b] - beats[a] - step) * ms for a, b in pairs]               # the same, a lost beat makes the gap one beat longer
    share = lambda xs, t: 100 * sum(abs(x) > t for x in xs) / len(xs) if xs else float("nan")
    big = lambda xs: max(map(abs, xs), default=float("nan"))
    late = [(c[1] - c[2]) * 1000 for c in d["calls"] if c[2] and c[1] * sr >= d["mark"]]   # start(when) called after `when`
    (c0, p0), (c1, p1) = d["clocks"]
    jank = [j[1] for j in d["jank"]]
    whole = round(sr * 0.03) - 1                # a complete click; one more if it starts between two samples
    used = [c for c in clicks if c[0] in set(beats.values())]
    row = {
        "impl": d["impl"], "bpm": bpm, "scene": d["scene"], "marker": d["marker"], "rep": d["rep"], "started_at": d["startedAt"],
        "expected": n, "detected": len(beats), "missing": n - len(beats), "extra": extra,
        "max_interval_error_ms": big(iv), "max_interval_error_with_lost_beats_ms": big(raw), "interval_sd_ms": st.pstdev(iv) if iv else float("nan"),
        "drift_end_ms": dev[ks[-1]] if ks else float("nan"), "last_beat": ks[-1] + 1 if ks else 0,
        "beats_off_gt10_pct": share(dev.values(), 10), "intervals_off_gt10_pct": share(iv, 10),
        "max_abs_deviation_ms": big(dev.values()), "rms_deviation_ms": math.sqrt(st.mean(x * x for x in dev.values())) if dev else float("nan"),
        "min_deviation_ms": min(dev.values(), default=float("nan")), "max_deviation_ms": max(dev.values(), default=float("nan")),
        "late_starts": sum(x > 0 for x in late), "latest_start_ms": max([0.0] + late),
        "stalls": len(jank), "stall_mean_ms": st.mean(jank) if jank else 0.0, "stall_max_ms": max(jank, default=0.0),
        "clicks_interrupted": sum(c[1] > whole + 1 for c in used), "clicks_cut_short": sum(c[1] < whole for c in used), "click_peak_min": min((c[2] for c in used), default=0.0), "click_peak_max": max((c[2] for c in used), default=0.0),
        "tab_audible": "/".join(sorted({str(t[0]).lower() for t in d["tab"]})), "visibility": d["visibility"],
        "audio_clock_ppm": ((c1 - c0) * 1000 / (p1 - p0) - 1) * 1e6, "underruns": d["playback"][0] if d["playback"] else "-",
        "sample_rate": sr, "output_latency_ms": d["outputLatency"] * 1000, "load1_start": d["loadStart"][0], "load1_end": d["loadEnd"][0],
        "page_errors": len(d["errors"]), "browser": d["browser"],
    }
    return row, dev


def load(src):
    runs = []
    for f in sorted(glob.glob(os.path.join(src, "*.json"))):
        with open(f) as h:
            runs.append(measure(json.load(h)))
    runs.sort(key=lambda r: (r[0]["marker"] != "on", r[0]["impl"], -r[0]["bpm"], SCENES.index(r[0]["scene"]), r[0]["rep"]))
    cells = {}
    for row, dev in runs:
        cells.setdefault((row["impl"], row["bpm"], row["scene"], row["marker"]), []).append((row, dev))
    return runs, cells


def differs(rows):
    """Decided before the runs: a cell gets two more runs if its runs are further apart than this."""
    span = lambda k: max(r[k] for r in rows) - min(r[k] for r in rows)
    return span("missing") > 0 or span("drift_end_ms") > 10 or span("max_interval_error_ms") > 25 or span("beats_off_gt10_pct") > 5


def num(v):
    return "—" if v != v else f"{v:.0f}" if abs(v) >= 99.5 else f"{v:.1f}" if abs(v) >= 9.95 else f"{v:.2f}" if abs(v) >= 0.095 else f"{v:.3f}"


def table(cells):
    out = ["| method | BPM | scene | expected beats | detected | missing | max interval error ms | drift at the end ms | beats off by more than 10 ms | intervals off by more than 10 ms |",
           "|---|---|---|---|---|---|---|---|---|---|"]
    for (impl, bpm, scene, marker), runs in cells:
        rows = [r for r, _ in runs]
        col = lambda k, f=num: "; ".join(f(r[k]) for r in rows)
        pct = lambda v: "—" if v != v else f"{v:.1f}%"
        out.append(f"| {impl} | {bpm} | {scene}{'' if marker == 'on' else ' (silent tab)'} | {rows[0]['expected']} | {col('detected', str)} | {col('missing', str)} | {col('max_interval_error_ms')} | "
                   f"{col('drift_end_ms')} | {col('beats_off_gt10_pct', pct)} | {col('intervals_off_gt10_pct', pct)} |")
    return "\n".join(out) + "\n"


def main():
    if sys.argv[1] == "--spread":
        for (impl, bpm, scene, marker), runs in load(sys.argv[2])[1].items():
            if marker == "on" and differs([r for r, _ in runs]):
                print(impl, bpm, scene)
        return
    runs, cells = load(sys.argv[1])
    dst = sys.argv[2]
    fmt = lambda v: f"{v:.4f}" if isinstance(v, float) else str(v)
    with open(os.path.join(dst, "runs.tsv"), "w") as w:
        w.write("\t".join(runs[0][0]) + "\n")
        for row, _ in runs:
            w.write("\t".join(fmt(v) for v in row.values()) + "\n")
    is_main = lambda key: key[0] in "ABCD" and key[3] == "on"
    main_cells = [(k, v) for k, v in cells.items() if is_main(k)]
    more = [(k, v) for k, v in cells.items() if not is_main(k)]
    with open(os.path.join(dst, "summary.md"), "w") as w:
        w.write("One value per run, in the order of the runs. Definitions: see README.md.\n\n" + table(main_cells))
        for row, _ in runs:
            if row["visibility"] != ("hidden" if row["scene"] == "background" else "visible"):
                w.write(f"\nCondition not met: {row['impl']} {row['bpm']} {row['scene']} run {row['rep']}: the page was {row['visibility']} at the end. The run is included above; see README.md.\n")
        if more:
            w.write("\nAdditional runs, not part of the comparison (see README.md):\n\n" + table(more))
    # median run of each cell by the RMS of its beat deviations (lower middle if the number of runs is even)
    with open(os.path.join(dst, "beat-deviation.csv"), "w", newline="") as h:
        w = csv.writer(h, lineterminator="\n")
        w.writerow(["method", "bpm", "scene", "rep", "beat", "ideal_ms", "deviation_ms"])
        for (impl, bpm, scene, _), rs in main_cells:
            row, dev = sorted(rs, key=lambda r: (r[0]["rms_deviation_ms"], r[0]["rep"]))[(len(rs) - 1) // 2]
            for k in range(row["expected"]):
                w.writerow([impl, bpm, scene, row["rep"], k + 1, f"{k * 60000 / bpm:.3f}", f"{dev[k]:.4f}" if k in dev else ""])
    print(open(os.path.join(dst, "summary.md")).read())


main()
