#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""python3 analyze.py <directory with the JSON records> <result directory>   (standard library only)
runs.tsv: one line per run; summary.md: runs of the same cell side by side. Columns are explained in README.md.
"""
import glob, json, math, os, statistics as st, sys

src, dst = sys.argv[1], sys.argv[2]
ORDER_I, ORDER_S = "ABCD", ["idle", "busy", "bg-audible", "bg-throttled"]
rows = []
for f in glob.glob(os.path.join(src, "*.json")):
    d = json.load(open(f))
    sr, bpm = d["sampleRate"], d["bpm"]
    step = sr * 60 / bpm  # ideal beat length (samples)
    on = [x for x in d["onsets"] if d["mark"] <= x < d["end"]]
    ms = 1000 / sr
    expected = math.floor(((d["end"] - on[0]) if on else (d["end"] - d["mark"])) / step) + 1
    # C: how long `when` had already passed at osc.start(when) (> 0 = too late). Past 30 ms both start and stop lie in the past and the click is silent
    late = [(c[1] - c[2]) * 1000 for c in d["calls"] if c[2] is not None and c[1] * sr >= d["mark"]]
    dev = [(b - a - step) * ms for a, b in zip(on, on[1:])] or [float("nan")]   # each interval against nominal
    pos = [(x - on[0] - k * step) * ms for k, x in enumerate(on)] or [float("nan")]  # click k against first click + k beats
    grid = [((x - on[0] + step / 2) % step - step / 2) * ms for x in on] or [float("nan")]  # distance to the nearest ideal beat: a lost beat does not count as late
    pct = lambda t: 100 * sum(abs(x) > t for x in dev) / len(dev) if dev[0] == dev[0] else dev[0]
    jank = [j[1] for j in d["jank"]]
    rows.append({
        "impl": d["impl"], "bpm": bpm, "scene": d["scene"], "rep": d["rep"],
        "clock": "device" if d["device"] else "muted",
        "sample_rate": sr, "window_s": round((d["end"] - d["mark"]) / sr, 3),
        "beats": len(on), "expected": expected,
        "mean_dev_ms": st.mean(dev), "sd_ms": st.pstdev(dev) if dev[0] == dev[0] else dev[0], "max_abs_dev_ms": max(map(abs, dev)),
        "min_dev_ms": min(dev), "max_dev_ms": max(dev),
        "missing": expected - len(on), "grid_end_ms": grid[-1], "grid_max_abs_ms": max(map(abs, grid)), "grid_gt5": sum(abs(x) > 5 for x in grid),
        "drift_end_ms": pos[-1], "pos_min_ms": min(pos), "pos_max_ms": max(pos),
        "pct_gt5": pct(5), "pct_gt10": pct(10), "pct_gt20": pct(20),
        "late_calls": sum(x > 0 for x in late), "late_calls_gt30ms": sum(x >= 30 for x in late), "late_max_ms": max([0.0] + late),
        "jank_n": len(jank), "jank_mean_ms": st.mean(jank) if jank else 0, "jank_max_ms": max(jank, default=0),
        "tab_audible": "/".join(sorted({str(x).lower() for x in d["audible"]})) or "-",
        "visibility": d["visibility"], "load1": round(d["load"][0], 2), "page_errors": len(d["errors"]),
        "browser": d["browser"], "started_at": d["startedAt"], "file": os.path.basename(f),
    })
rows.sort(key=lambda r: (r["clock"] == "device" and r["scene"] == "idle", ORDER_I.index(r["impl"]), -r["bpm"], ORDER_S.index(r["scene"]), r["rep"]))
fmt = lambda v: f"{v:.4f}" if isinstance(v, float) else str(v)
with open(os.path.join(dst, "runs.tsv"), "w") as w:
    w.write("\t".join(rows[0]) + "\n")
    for r in rows:
        w.write("\t".join(fmt(v) for v in r.values()) + "\n")

n2 = lambda v: "—" if v != v else f"{v:.2f}" if abs(v) >= 0.095 else f"{v:.3f}"
cells = {}
for r in rows:
    if r["clock"] == "device" and r["scene"] == "idle": continue
    cells.setdefault((r["impl"], r["bpm"], r["scene"]), []).append(r)
with open(os.path.join(dst, "summary.md"), "w") as w:
    w.write("| method | BPM | scene | beats / expected | interval SD ms | interval max deviation ms | drift at the end ms (lost beats count as late) | end offset from the nearest beat ms (lost beats ignored) | >5 ms | >10 ms | >20 ms |\n|---|---|---|---|---|---|---|---|---|---|---|\n")
    for (i, b, s), rs in cells.items():
        j = lambda f: "; ".join(f(r) for r in rs)
        w.write(f"| {i} | {b} | {s} | {j(lambda r: str(r['beats'])+'/'+str(r['expected']))} | " + " | ".join(j(lambda r, k=k: n2(r[k])) for k in ("sd_ms", "max_abs_dev_ms", "drift_end_ms", "grid_end_ms")) + " | "
                + " | ".join(j(lambda r, k=k: "—" if r[k] != r[k] else f"{r[k]:.1f}%") for k in ("pct_gt5", "pct_gt10", "pct_gt20")) + " |\n")
print(open(os.path.join(dst, "summary.md")).read())
