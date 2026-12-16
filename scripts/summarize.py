#!/usr/bin/env python3
"""Print throughput and DCE tables from results/results.csv, and FDelta's
mean speedup over each baseline.

    python3 scripts/summarize.py [results/results.csv]
"""
import csv
import sys
from collections import defaultdict

path = sys.argv[1] if len(sys.argv) > 1 else "results/results.csv"
thr = defaultdict(dict)
dce = defaultdict(dict)
encoders = []
for row in csv.DictReader(open(path)):
    ds, enc = row["dataset"], row["encoder"]
    if enc not in encoders:
        encoders.append(enc)
    thr[ds][enc] = float(row["throughput_mb_s"])
    dce[ds][enc] = float(row["dce_pct"])


def table(title, data, fmt):
    print(f"\n{title}")
    print(f"{'dataset':<14}" + "".join(f"{e:>10}" for e in encoders))
    for ds in data:
        cells = "".join(
            f"{fmt.format(data[ds][e]):>10}" if e in data[ds] else f"{'-':>10}"
            for e in encoders)
        print(f"{ds:<14}{cells}")


table("Encode throughput (MB/s)", thr, "{:.0f}")
table("Delta compression efficiency, DCE (%)", dce, "{:.2f}")

if "fdelta" in encoders:
    print("\nFDelta speedup, mean over datasets of per-dataset throughput ratio")
    for e in encoders:
        if e == "fdelta":
            continue
        r = [thr[ds]["fdelta"] / thr[ds][e]
             for ds in thr if "fdelta" in thr[ds] and e in thr[ds]]
        if r:
            print(f"  vs {e:<8} {sum(r) / len(r):6.1f}x   ({len(r)} datasets)")
