#!/usr/bin/env python3
"""Turn benchmark CSVs from the app into Markdown tables for the README.

Usage: python3 tools/bench_table.py bench-old3ds.csv bench-new3ds.csv ...

Hold L and press Y in OpenUI 3DS to run the benchmark. It writes the CSV to
sdmc:/3ds/openui3ds/bench-<model>.csv, or bench-<model>-3d.csv with the 3D slider up.
The numbers here use the same rules as the summary the app shows at the end of a run.
"""

import csv
import sys
from collections import OrderedDict

MODELS = {"old3ds": "Old 3DS", "new3ds": "New 3DS", "sim": "Desktop simulator"}


def percentile(values, p):
    # Nearest rank, as in app/bench.cpp
    if not values:
        return 0.0
    v = sorted(values)
    return v[int(p * (len(v) - 1) + 0.5)]


def table(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        return f"{path}: no rows\n"
    model = rows[0]["model"]
    slider = float(rows[0]["slider3d"])
    groups = OrderedDict()
    for r in rows:
        groups.setdefault(r["demo"], []).append(r)
    groups["All demos"] = rows

    def draw_ms(r):
        # On a 3DS, citro3d's CPU time for the frame, which leaves out the wait for vsync.
        # The simulator has no such counter, so it uses the whole renderFrame call.
        return float(r["c3d_cpu_ms"]) if model != "sim" else float(r["frame_us"]) / 1000.0

    title = f"{MODELS.get(model, model)}, 3D slider {'on' if slider > 0.01 else 'off'}"
    out = [f"**{title}**", "",
           "| Demo | Chunks | Parse and evaluate, ms (median / p95) | Layout and draw, ms (median / p95) "
           "| GPU, ms (median) | Min FPS | Peak heap, MB |",
           "|---|---:|---:|---:|---:|---:|---:|"]
    for name, rs in groups.items():
        parse = [float(r["parse_eval_us"]) / 1000.0 for r in rs]
        draw = [draw_ms(r) for r in rs]
        gpu = [float(r["c3d_gpu_ms"]) for r in rs]
        slowest = max(float(r["parse_eval_us"]) + float(r["frame_us"]) for r in rs)
        heap = max(int(r["heap_bytes"]) for r in rs) / 1048576.0
        label = f"**{name}**" if name == "All demos" else name
        out.append(f"| {label} | {len(rs)} | {percentile(parse, 0.5):.2f} / {percentile(parse, 0.95):.2f} "
                   f"| {percentile(draw, 0.5):.2f} / {percentile(draw, 0.95):.2f} "
                   f"| {percentile(gpu, 0.5):.2f} | {1e6 / slowest:.0f} | {heap:.1f} |")
    return "\n".join(out) + "\n"


def main():
    if len(sys.argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    print("\n".join(table(p) for p in sys.argv[1:]), end="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
