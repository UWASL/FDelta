#!/usr/bin/env python3
"""Draw the paper's Figure 10 (throughput) and Figure 13 (DCE) from
results/results.csv, as SVG files that open in any web browser.

    python3 scripts/plot_results.py [results/results.csv]

Writes results/figure10_throughput.svg and results/figure13_dce.svg. Uses only
the Python standard library. Colours, encoder order and dataset order are the
paper's.
"""
import csv
import sys
from pathlib import Path

ENCODERS = ["zdelta", "xdelta", "ddelta", "edelta", "gdelta", "fdelta"]
ENCODER_LABEL = {"zdelta": "ZDelta", "xdelta": "XDelta", "ddelta": "DDelta",
                 "edelta": "EDelta", "gdelta": "GDelta", "fdelta": "FDelta"}
COLOR = {"zdelta": "#F28E2B", "xdelta": "#4E79A7", "ddelta": "#B07AA1",
         "edelta": "#E15759", "gdelta": "#59A14F", "fdelta": "#76B7B2"}
DATASETS = ["tpcc", "docker", "redis", "maps", "news", "chrome",
            "gnu_versions", "linux", "debian", "wiki"]
DATASET_LABEL = {"tpcc": "TPC", "docker": "DKR", "redis": "RDS", "maps": "MAP",
                 "news": "NWS", "chrome": "CRM", "gnu_versions": "GNU",
                 "linux": "LNX", "debian": "DBN", "wiki": "WKI"}

WIDTH, HEIGHT = 960, 380
LEFT, RIGHT, TOP, BOTTOM = 70, 20, 60, 40
FONT = 'font-family="Helvetica, Arial, sans-serif"'


def load(path):
    rows = {}
    for r in csv.DictReader(open(path)):
        rows.setdefault(r["dataset"], {})[r["encoder"]] = (
            float(r["throughput_mb_s"]), float(r["dce_pct"]))
    datasets = [d for d in DATASETS if d in rows]
    datasets += sorted(d for d in rows if d not in DATASETS)
    encoders = [e for e in ENCODERS if any(e in rows[d] for d in datasets)]
    return rows, datasets, encoders


def bar_chart(datasets, encoders, value, y_min, y_max, y_step, y_label,
              title, note, annotate=None):
    """Grouped bars: one group per dataset, one bar per encoder."""
    plot_w = WIDTH - LEFT - RIGHT
    plot_h = HEIGHT - TOP - BOTTOM
    group_w = plot_w / len(datasets)
    bar_w = group_w * 0.8 / len(encoders)

    def y(v):
        v = min(max(v, y_min), y_max)
        return TOP + plot_h * (1 - (v - y_min) / (y_max - y_min))

    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" '
           f'height="{HEIGHT}" viewBox="0 0 {WIDTH} {HEIGHT}">',
           f'<rect width="{WIDTH}" height="{HEIGHT}" fill="white"/>',
           f'<text x="{LEFT}" y="18" font-size="14" font-weight="bold" {FONT}>'
           f'{title}</text>',
           f'<text x="{WIDTH - RIGHT}" y="18" font-size="11" text-anchor="end" '
           f'fill="#555" {FONT}>{note}</text>']

    # Legend.
    x = LEFT
    for e in encoders:
        out.append(f'<rect x="{x}" y="30" width="12" height="12" '
                   f'fill="{COLOR.get(e, "#999")}" stroke="black" stroke-width="0.5"/>')
        out.append(f'<text x="{x + 16}" y="40" font-size="12" {FONT}>'
                   f'{ENCODER_LABEL.get(e, e)}</text>')
        x += 90

    # Y grid and ticks.
    t = y_min
    while t <= y_max + 1e-9:
        out.append(f'<line x1="{LEFT}" x2="{WIDTH - RIGHT}" y1="{y(t):.1f}" '
                   f'y2="{y(t):.1f}" stroke="#ddd" stroke-width="0.7"/>')
        out.append(f'<text x="{LEFT - 6}" y="{y(t) + 4:.1f}" font-size="11" '
                   f'text-anchor="end" {FONT}>{t:g}</text>')
        t += y_step
    out.append(f'<text x="18" y="{TOP + plot_h / 2}" font-size="12" '
               f'text-anchor="middle" transform="rotate(-90 18 {TOP + plot_h / 2})" '
               f'{FONT}>{y_label}</text>')

    # Bars.
    for gi, d in enumerate(datasets):
        x0 = LEFT + gi * group_w + group_w * 0.1
        for ei, e in enumerate(encoders):
            v = value(d, e)
            if v is None:
                continue
            bx = x0 + ei * bar_w
            out.append(f'<rect x="{bx:.1f}" y="{y(v):.1f}" width="{bar_w:.1f}" '
                       f'height="{y(y_min) - y(v):.1f}" fill="{COLOR.get(e, "#999")}" '
                       f'stroke="black" stroke-width="0.5">'
                       f'<title>{DATASET_LABEL.get(d, d)} {ENCODER_LABEL.get(e, e)}: '
                       f'{v:.2f}</title></rect>')
            if annotate and annotate(d, e):
                cx, cy = bx + bar_w / 2, y(v) - 4
                out.append(f'<text x="{cx:.1f}" y="{cy:.1f}" font-size="11" '
                           f'transform="rotate(-90 {cx:.1f} {cy:.1f})" '
                           f'dominant-baseline="middle" {FONT}>{annotate(d, e)}</text>')
        out.append(f'<text x="{LEFT + (gi + 0.5) * group_w:.1f}" '
                   f'y="{HEIGHT - BOTTOM + 18}" font-size="12" text-anchor="middle" '
                   f'{FONT}>{DATASET_LABEL.get(d, d)}</text>')

    out.append(f'<rect x="{LEFT}" y="{TOP}" width="{plot_w}" height="{plot_h}" '
               f'fill="none" stroke="black" stroke-width="0.8"/>')
    out.append('</svg>')
    return "\n".join(out) + "\n"


def nice_step(top):
    for step in (0.5, 1, 2, 5, 10, 20):
        if top / step <= 8:
            return step
    return 50


def main():
    path = Path(sys.argv[1] if len(sys.argv) > 1 else "results/results.csv")
    rows, datasets, encoders = load(path)
    if not datasets:
        sys.exit(f"no results in {path}")

    def gbs(d, e):
        r = rows[d].get(e)
        return r[0] / 1024 if r else None

    def dce(d, e):
        r = rows[d].get(e)
        return r[1] if r else None

    # Above each FDelta bar: how much faster it is than the fastest other
    # encoder on that dataset, as in the paper.
    def speedup(d, e):
        if e != "fdelta":
            return None
        others = [gbs(d, o) for o in encoders if o != "fdelta" and gbs(d, o)]
        if not others or gbs(d, e) is None:
            return None
        return "%.1fx" % (gbs(d, e) / max(others))

    top = max(v for d in datasets for e in encoders
              if (v := gbs(d, e)) is not None)
    step = nice_step(top * 1.25)
    y_max = step * (int(top * 1.25 / step) + 1)

    out_dir = path.parent
    fig10 = out_dir / "figure10_throughput.svg"
    fig10.write_text(bar_chart(
        datasets, encoders, gbs, 0, y_max, step, "Throughput (GB/s)",
        "Figure 10: encoding throughput",
        "number above each FDelta bar: speedup over the fastest other encoder",
        annotate=speedup))

    fig13 = out_dir / "figure13_dce.svg"
    fig13.write_text(bar_chart(
        datasets, encoders, dce, 0, 100, 10, "DCE (%)",
        "Figure 13: delta compression efficiency", ""))

    print(f"wrote {fig10}")
    print(f"wrote {fig13}")


if __name__ == "__main__":
    main()
