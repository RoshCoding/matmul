# matmul

**Fast matrix multiplication in C, built one optimization at a time, with every step tested
and measured.**

Matrix multiplication sits at the heart of graphics, simulation and machine learning. The
textbook version is a few lines long and very slow. This project starts from that version and
speeds it up in stages, keeping each one, so that you can see **what each technique does, why it
works, and how much it really gains**.

**So far, it is 14 to 170 times faster than the textbook version**, depending on the matrix size, and
still on one CPU core.

## Results

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/performance-dark.svg">
  <img alt="Speed by matrix size for four versions. Naive is slowest everywhere. Reorder is much faster, but loses half its speed between n = 512 and n = 1024. Blocked and AVX2 stay level on large matrices, and AVX2 is fastest at every size." src="docs/img/performance-light.svg">
</picture>

Speeds are in GFLOP/s: billions of floating-point operations per second. **Higher is better.**

| Matrix size | Naive | Loop reorder | Blocked | AVX2 | Total speedup |
|---:|---:|---:|---:|---:|---:|
| 64 | 7.09 | 55.7 | 88.7 | 98.6 | **13.9x** |
| 127 | 6.76 | 36.4 | 92.3 | 110.6 | **16.4x** |
| 128 | 6.34 | 54.0 | 95.2 | 113.2 | **17.8x** |
| 255 | 5.95 | 37.8 | 100.8 | 126.0 | **21.2x** |
| 256 | 3.69 | 51.6 | 103.6 | 127.5 | **34.5x** |
| 511 | 5.10 | 38.3 | 104.5 | 130.2 | **25.5x** |
| 512 | 2.72 | 52.2 | 106.0 | 131.5 | **48.3x** |
| 1023 | 4.80 | 25.6 | 104.6 | 129.5 | **27.0x** |
| 1024 | 0.78 | 26.2 | 105.0 | 131.7 | **170x** |
| 2047 | not run | 22.8 | 101.3 | 128.7 | - |
| 2048 | not run | 22.3 | 105.1 | 131.4 | - |

Measured on **one performance core of an Intel Core Ultra 7 258V**, on AC power, with GCC
16.2.1. Each number is the middle of three runs. Raw data: `results/2026-12-24-18*-74058ef.csv`.

**What the numbers say:**

- **Large matrices no longer slow it down.** Loop reorder loses half its speed on them. The two
  newer versions work on pieces that fit in cache, and stay level.
- **Hand-written AVX2 beats the compiler by 11-27%.** It comes from using every vector register
  deliberately. The [stage 3 document](docs/stage-3-avx2.md) walks through the code.
- **The 170x is not typical.** The naive version is unusually slow at n = 1024, because its memory
  accesses compete for the same few cache slots. **At n = 1023, the speedup is 27.0x.**
- **One core is nearly used up.** AVX2 runs at about 90% of this core's limit, which a separate test
  put at about 144 GFLOP/s. The next big step is to use more cores.
- **It has not been compared with a professional library yet.** That comes in the last stage.

## Stages

| Stage | What it adds | Status |
|---|---|---|
| [0. Naive](docs/stage-0-naive.md) | The textbook triple loop, tests and benchmark | **Done** |
| [1. Loop reorder](docs/stage-1-reorder.md) | A loop order that suits the cache | **Done** |
| [2. Blocking and packing](docs/stage-2-blocking.md) | Working on pieces small enough to stay in cache | **Done** |
| [3. AVX2/FMA](docs/stage-3-avx2.md) | Hand-written vector code | **Done** |
| 4. OpenMP | Several CPU cores at once | Planned |
| 5. Comparison | All stages against OpenBLAS, a widely used fast library | Planned |

## Why this project exists

**To learn, and to show the work.** It is easy to read that caches, vector instructions and
threads make code fast. It is harder to know how much each one contributes. Adding them one at a
time, on real hardware, answers that. The project is written so that others can check the
results and learn from them too.

## Why you can trust the numbers

- **Every version is kept**, tested and measured again alongside the newer ones.
- **Every version passes 20,376 test cases**, checked against a higher-precision answer. The
  tests are also checked: deliberately broken versions must be rejected.
- **Every speedup comes from saved data** in `results/`, along with the conditions it was
  measured under.
- **Unclear results are labelled.** A difference smaller than the measurement noise is not
  reported as a speedup.
- **Wrong predictions are written down** in the stage documents, next to the right ones.

## Try it

You need Linux, GCC, Make, Python 3 and an x86-64 processor. Without AVX2 and FMA, stage 3 falls
back to the stage 2 code.

```sh
make test          # check that every version is correct (a few seconds)
tests/verify.sh    # every accuracy check, including memory errors (about a minute)
make bench         # measure speeds on your machine (a few minutes)
```

`make bench` refuses to run on battery power, because the results would not be comparable. Your
numbers will differ from those above.

## Find your way around

| Path | What is there |
|---|---|
| `src/stage*.c` | **The kernels**, one file per stage |
| `src/matmul.h` | What every version must do |
| `tests/` | Accuracy tests and the verification script |
| `bench/` | Benchmark program, comparison and chart scripts |
| `results/` | Raw benchmark data |
| [docs/testing.md](docs/testing.md) | How correctness is checked |
| [docs/benchmarking.md](docs/benchmarking.md) | How speed is measured |
| [CONTRIBUTING.md](CONTRIBUTING.md) | How to add or change something |

## License

[MIT](LICENSE)
