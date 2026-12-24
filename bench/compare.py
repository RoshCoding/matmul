#!/usr/bin/env python3
"""Compare versions across benchmark CSVs.

usage: python3 bench/compare.py [--base NAME] results/A.csv results/B.csv ...

Give it the CSVs from repeated runs of the same code. For each version and size it takes
the median of the runs' medians, and the speedup over the base version (default: naive).

Runs that are not reportable, or were made under different conditions, are refused. A
speedup smaller than the measured variation is marked "unclear", and none is shown at a
size where either version was not run.
"""
import argparse
import csv
import statistics
import sys

# These must be the same in every file for the numbers to be comparable.
CONDITIONS = ["cpu", "core", "governor", "power_preference", "on_ac", "huge_pages",
              "compiler", "flags", "commit"]


def load(path):
    """Return the '# key: value' header and the data rows of one CSV."""
    with open(path) as f:
        lines = f.readlines()
    header = dict(line[2:].rstrip("\n").split(": ", 1) for line in lines if line.startswith("# "))
    rows = list(csv.DictReader(line for line in lines if not line.startswith("#")))
    return header, rows


def main():
    parser = argparse.ArgumentParser(description="Compare versions across benchmark CSVs.")
    parser.add_argument("--base", default="naive")
    parser.add_argument("files", nargs="+")
    args = parser.parse_args()

    first = None
    order = []      # versions, in the order they were benchmarked
    samples = {}    # (version, threads, n) -> [(median GFLOP/s, spread %), one per run]
    for path in args.files:
        header, rows = load(path)
        if header.get("reportable") != "yes":
            sys.exit(f"{path}: not a reportable run")
        conditions = {key: header.get(key) for key in CONDITIONS}
        first = first or conditions
        for key in CONDITIONS:
            if conditions[key] != first[key]:
                sys.exit(f"{path}: {key} is {conditions[key]!r}, but the first file has {first[key]!r}")
        for row in rows:
            version, threads, n = row["version"], int(row["threads"]), int(row["n"])
            if (version, threads) not in order:
                order.append((version, threads))
            samples.setdefault((version, threads, n), []).append(
                (float(row["gflops_median"]), float(row["spread_pct"])))

    if args.base not in [version for version, _ in order]:
        sys.exit(f"no results for the base version {args.base!r}")

    def summary(key):
        medians = [median for median, _ in samples[key]]
        middle = statistics.median(medians)
        between = (max(medians) - min(medians)) / middle * 100
        within = max(spread for _, spread in samples[key])
        return middle, between, within

    print(f"{len(args.files)} runs at commit {first['commit']}")
    print(f"{'version':12} {'threads':>7} {'n':>5} {'GFLOP/s':>9} {'between':>8} {'within':>7}"
          f"  speedup vs {args.base}")
    for version, threads in order:
        for n in sorted(n for v, t, n in samples if (v, t) == (version, threads)):
            speed, between, within = summary((version, threads, n))
            note = ""
            base_key = (args.base, threads, n)
            if version != args.base:
                if base_key not in samples:
                    note = f"- ({args.base} not run)"
                else:
                    base_speed, base_between, base_within = summary(base_key)
                    ratio = speed / base_speed
                    noise = max(between, within, base_between, base_within)
                    note = f"{ratio:.2f}x"
                    if abs(ratio - 1) * 100 <= noise:
                        note += " (unclear: within the variation)"
            print(f"{version:12} {threads:7} {n:5} {speed:9.3f} {between:7.1f}% {within:6.1f}%  {note}")


if __name__ == "__main__":
    main()
