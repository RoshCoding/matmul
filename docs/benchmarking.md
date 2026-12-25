# How speed is measured

**The rule: no speedup is reported without a benchmark behind it.** This page explains how the
numbers are made and what makes them comparable.

## Running a benchmark

```sh
make bench                                          # all versions, all sizes
make bench BENCH_ARGS="--version reorder --size 512"  # one version, one size
```

Each run prints a table and saves a CSV in `results/`, named after the date, time and commit.

To work out speedups, run it **three times**, then compare the files from that commit:

```sh
python3 bench/compare.py results/*-454b30f.csv
```

To redraw the chart (needs matplotlib):

```sh
python3 bench/plot.py --out docs/img/performance results/*-454b30f.csv
```

## The unit

**GFLOP/s** means billions of floating-point operations per second. Multiplying two n x n matrices
takes `n^3` multiplications and `n^3` additions, so:

    GFLOP/s = 2 * n^3 / seconds / 1,000,000,000

Unlike seconds, this can be compared across sizes. If a version keeps its speed as matrices grow,
the number stays the same.

## How each number is made

- **11 samples per size**, each at least 0.05 seconds long. The median is reported.
- **Fresh matrices for every sample.** Speed can depend on where the matrices land in memory. With
  a single set, a run can look steady and still be unrepresentative.
- **One performance core.** Some CPUs mix fast and slow cores, so the program is pinned to a fast
  one.
- **Freed memory is kept.** Versions that pack allocate buffers on every call. Without this setting,
  page faults can slow some sizes by up to a fifth, depending on what ran before.
- **The same compiler flags for every version**, so differences come from the code.
- **Power-of-two sizes and their odd neighbours**, such as 1023 and 1024. They can behave very
  differently, and testing only one kind would mislead.
- **Naive stops at n = 1024**, because larger sizes take too long.

## When a result counts

Each CSV is marked `reportable: yes` or `no`. It is only reportable if:

- the machine was **on AC power** from start to finish,
- the code was **committed**, so that the results can be traced to an exact version,
- no version had to **fall back** to an earlier one because the CPU lacks AVX2 or FMA,
- the program could make the system **keep freed memory** (it can with glibc, the usual C library on
  Linux).

`--allow-battery` allows a run on battery for trying things out, but it is never reportable.

`compare.py` refuses runs that are not reportable, and runs made with a different CPU, commit,
compiler, flags or power setting.

## Claiming a speedup

- **Both versions must be measured in the same runs**, at the same size and thread count.
- **Always give the size.** A single number hides a lot: in stage 1 the speedup ranges from 5.3x
  to 33.8x.
- **A difference smaller than the noise is not a speedup.** `compare.py` marks these "unclear".
- **Slower results are reported too.**

## Reading the variation columns

`compare.py` prints two percentages:

- **between**: how far apart the medians of the separate runs were.
- **within**: the largest gap between the fastest and slowest sample inside one run.

Small numbers mean a trustworthy result. A large "within" with a small "between" means that single
samples vary, but the median is steady. Naive at n = 256 is an example, and the
[stage 0 document](stage-0-naive.md) explains why.

## On your own machine

Your numbers will differ, and possibly the pattern too, since it depends on cache sizes and
memory speed. **Close other programs and plug in**: light use of the laptop alone made our results
1-5% slower. Compare only runs from the same machine.

By default the benchmark uses CPU 1. Use `BENCH_ARGS="--core 3"` to pick another.
