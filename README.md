# matmul

**Fast matrix multiplication in C, built one optimization at a time, with every step tested
and measured.**

Matrix multiplication sits at the heart of graphics, simulation and machine learning. The
textbook version is a few lines long and very slow. This project starts from that version and
speeds it up in stages, keeping each one, so that you can see **what each technique does, why it
works, and how much it really gains**.

**So far, changing only the order of the loops makes it 5 to 34 times faster**, depending on
the matrix size, with no hand-written vector code and still on one CPU core.

## Results

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/performance-dark.svg">
  <img alt="Speed by matrix size for the naive and reordered versions. The reordered version is faster at every size, and drops by about half between n = 512 and n = 1024." src="docs/img/performance-light.svg">
</picture>

Speeds are in GFLOP/s: billions of floating-point operations per second. **Higher is better.**

| Matrix size | Naive | Loop reorder | Speedup |
|---:|---:|---:|---:|
| 64 | 7.14 | 55.4 | **7.8x** |
| 127 | 6.74 | 36.8 | **5.5x** |
| 128 | 6.36 | 54.7 | **8.6x** |
| 255 | 5.97 | 38.2 | **6.4x** |
| 256 | 3.67 | 52.9 | **14.4x** |
| 511 | 5.08 | 38.8 | **7.7x** |
| 512 | 2.60 | 53.4 | **20.5x** |
| 1023 | 4.83 | 25.8 | **5.3x** |
| 1024 | 0.77 | 26.1 | **33.8x** |
| 2047 | not run | 22.5 | - |
| 2048 | not run | 22.6 | - |

Measured on **one performance core of an Intel Core Ultra 7 258V**, on AC power, with GCC
16.2.1. Each number is the middle of three runs. Raw data: `results/2026-12-24-09*-454b30f.csv`.

**What the numbers say:**

- **The 33.8x is not typical.** The naive version is unusually slow at n = 1024, because its
  memory accesses compete for the same few cache slots. **At n = 1023, the speedup is 5.3x.**
- **Not all of the gain comes from memory access.** The new loop order also lets the compiler
  process eight numbers at once. At small sizes, that matters most.
- **There is still plenty to gain.** Speed halves once the matrices outgrow the L2 cache, and
  odd sizes are slower because their rows are misaligned in memory. The next stage targets both.
- **It has not been compared with a professional library yet.** That comes in the last stage.

## Stages

| Stage | What it adds | Status |
|---|---|---|
| [0. Naive](docs/stage-0-naive.md) | The textbook triple loop, tests and benchmark | **Done** |
| [1. Loop reorder](docs/stage-1-reorder.md) | A loop order that suits the cache | **Done** |
| 2. Blocking and packing | Working on pieces small enough to stay in cache | Planned |
| 3. AVX2/FMA | Hand-written vector code | Planned |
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

You need Linux, GCC, Make, Python 3 and an x86-64 processor.

```sh
make test          # check that every version is correct (a few seconds)
tests/verify.sh    # every accuracy check, including memory errors (about 20 seconds)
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
