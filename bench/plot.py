#!/usr/bin/env python3
"""Draw speed against matrix size from benchmark CSVs, as a light and a dark SVG.

usage: python3 bench/plot.py --out docs/img/performance results/A.csv results/B.csv ...

Writes <out>-light.svg and <out>-dark.svg. Each point is the median of the runs' medians.
Needs matplotlib. Refuses the same files that compare.py refuses.
"""
import argparse
import statistics
import sys

import matplotlib

matplotlib.use("svg")
import matplotlib.pyplot as plt

from compare import CONDITIONS, load

# One fixed color per version, so a version keeps its color as more are added.
THEMES = {
    "light": {"surface": "#ffffff", "text": "#191919", "muted": "#666666", "grid": "#e6e6e6",
              "series": ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17"]},
    "dark": {"surface": "#191919", "text": "#efefef", "muted": "#9c9c9c", "grid": "#333333",
             "series": ["#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23"]},
}


def read(paths):
    """Return {version: {n: GFLOP/s}} in benchmark order, and the shared conditions."""
    first, runs = None, {}
    for path in paths:
        header, rows = load(path)
        if header.get("reportable") != "yes":
            sys.exit(f"{path}: not a reportable run")
        conditions = {key: header.get(key) for key in CONDITIONS}
        first = first or conditions
        if conditions != first:
            sys.exit(f"{path}: made under different conditions from the first file")
        for row in rows:
            if row["threads"] != "1":
                sys.exit(f"{path}: only single-threaded results can be drawn so far")
            runs.setdefault(row["version"], {}).setdefault(int(row["n"]), []).append(
                float(row["gflops_median"]))
    speeds = {version: {n: statistics.median(values) for n, values in sorted(sizes.items())}
              for version, sizes in runs.items()}
    return speeds, first


def draw(speeds, conditions, theme, path):
    plt.rcParams.update({"font.family": "sans-serif", "font.size": 11, "svg.fonttype": "path",
                         "svg.hashsalt": "matmul"})
    # Separate panels, because alignment makes these two kinds of size behave differently.
    # Joining them with one line would draw a zigzag that hides both trends.
    panels = [("Powers of two", lambda n: n & (n - 1) == 0),
              ("One less than a power of two", lambda n: n & (n + 1) == 0)]
    fig, axes = plt.subplots(1, 2, figsize=(9, 4.4), sharey=True, facecolor=theme["surface"])

    for ax, (title, belongs) in zip(axes, panels):
        ax.set_facecolor(theme["surface"])
        ax.set_xscale("log", base=2)
        ticks = sorted({n for points in speeds.values() for n in points if belongs(n)})
        for color, (version, points) in zip(theme["series"], speeds.items()):
            sizes = [n for n in points if belongs(n)]
            values = [points[n] for n in sizes]
            ax.plot(sizes, values, color=color, linewidth=2, marker="o", markersize=8,
                    markeredgecolor=theme["surface"], markeredgewidth=2,
                    solid_capstyle="round", solid_joinstyle="round", clip_on=False, zorder=3)
            ax.annotate(version, (sizes[-1], values[-1]), xytext=(9, 0),
                        textcoords="offset points", va="center", color=theme["text"])
        ax.set_xticks(ticks, [str(tick) for tick in ticks])
        ax.minorticks_off()
        ax.set_xlim(58, 4300)
        ax.set_ylim(0, None)
        ax.grid(axis="y", color=theme["grid"], linewidth=1)
        ax.set_axisbelow(True)
        for side in ("top", "right", "left"):
            ax.spines[side].set_visible(False)
        ax.spines["bottom"].set_color(theme["grid"])
        ax.tick_params(colors=theme["muted"], length=0)
        ax.set_xlabel("Matrix size n", color=theme["muted"])
        ax.set_title(title, loc="left", color=theme["text"], fontsize=11)

    fig.suptitle("Speed in GFLOP/s (higher is better)", x=0.012, y=0.975, ha="left",
                 color=theme["text"], fontsize=14)
    fig.text(0.012, 0.875, f"One P-core, float32, commit {conditions['commit']}",
             color=theme["muted"], fontsize=10)
    fig.tight_layout(rect=(0, 0, 1, 0.89))
    fig.savefig(path, facecolor=theme["surface"], metadata={"Date": None, "Creator": None})
    plt.close(fig)
    print(f"wrote {path}")


def main():
    parser = argparse.ArgumentParser(description="Draw speed against matrix size.")
    parser.add_argument("--out", required=True, help="output path without -light.svg/-dark.svg")
    parser.add_argument("files", nargs="+")
    args = parser.parse_args()
    speeds, conditions = read(args.files)
    if len(speeds) > len(THEMES["light"]["series"]):
        sys.exit("more versions than colors")
    for name, theme in THEMES.items():
        draw(speeds, conditions, theme, f"{args.out}-{name}.svg")


if __name__ == "__main__":
    main()
