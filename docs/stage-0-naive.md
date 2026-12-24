# Stage 0: the naive version

## The idea

Matrix multiply computes `C += A*B`, where A is m x k, B is k x n and C is m x n. Each
element of C gains the dot product of one row of A and one column of B:

    C[i][j] += A[i][0]*B[0][j] + A[i][1]*B[1][j] + ... + A[i][k-1]*B[k-1][j]

The naive version is that formula written as three nested loops: every row `i`, every
column `j`, then every step `p` of the dot product. It does `m*n*k` multiplications and
as many additions, so doubling the size of a square matrix means eight times the work.

This version stays unoptimized. Later stages are tested and measured against it.

## How the code works

The kernel is in `src/stage0_naive.c`.

**Row strides.** Matrices are stored row by row in one flat array, so element (i, j) of A
is `A[i * lda + j]`. The stride `lda` is the distance between the starts of two rows. It
can be larger than the row length, which lets the function work on part of a bigger
matrix. The blocking stage relies on this.

**`restrict`.** This promises the compiler that C does not overlap A or B. Without it, the
compiler must assume that writing to C might change A or B.

**The registry.** `src/versions.c` lists every version. The tests and the benchmark both
loop over that list, so a new stage needs one new file and one new line there, plus its
declaration in `src/matmul.h`.

## Why it should be slow on this CPU

The inner loop moves through the two inputs very differently:

- **A is read along a row.** Neighbouring values share a 64-byte cache line, so one line
  brings in 16 useful floats.
- **B is read down a column.** Each step jumps a whole row ahead. For all but tiny
  matrices, each value comes from a different cache line, and the other 15 floats in that
  line go unused for now.

**Power-of-two sizes should be worse.** A cache can only keep an address in one small group
of slots, called a set, chosen by some of the address bits. The P-core's 48 KB L1 data
cache has 64 sets of 12 lines. At n = 1024 a row is exactly 4096 bytes, so every step down
a column of B lands in the *same* L1 set. Only 12 lines fit there, while the column needs
1024. At n = 1023 the steps spread over different sets. The benchmark runs both sizes to
show the difference.

## What the compiler does with it

`make vec-report` says that GCC vectorizes the inner loop with 16-byte vectors. That is
less than it sounds. The generated code collects four values from a column of B,
multiplies them by four values of A in one instruction, then adds the four products to the
sum **one at a time**.

Float addition is rounded, so a different order can give a slightly different answer. GCC
only reorders a sum when given `-ffast-math`, which this project does not use. The chain of
additions, each waiting for the one before, therefore remains.

## How it is tested

Naive is the reference for later stages, so it is checked independently first: against
answers worked out by hand, and against a double-precision multiply in the test file.

Every version then goes through these checks:

| Check | What it catches |
|---|---|
| Small integer inputs must match exactly | Any wrong, missing or repeated term |
| Random inputs must match within a rounding bound | Errors that only appear with rounding |
| Many shapes, including sizes of 1 and odd sizes | Mistakes at the edges |
| NaN in the padding of A and B | Reading outside the matrix |
| Marker values in C's padding | Writing outside the matrix |
| C starts non-zero | Overwriting instead of adding |
| A, B and C each have a different row stride | Using one matrix's stride for another |
| Matrices shifted by one float | Assuming aligned memory |

**Why integers can match exactly:** float32 represents every whole number up to 2^24
exactly. The test values are small enough that no sum gets near that limit, so nothing is
rounded and the order of additions cannot matter.

**The rounding bound:** for random inputs, a version may differ from naive by at most
`2 * gamma(k+1) * (|C| + |A||B|)`, where `gamma(n) = n*u / (1 - n*u)` and `u = 2^-24`. This
is the standard worst-case bound for a sum of this length, doubled because both sides are
rounded.

The tests also check themselves: multiplies with one deliberate mistake each must be rejected,
or the test program fails. The tests have grown since this stage; [testing.md](testing.md)
describes them as they are now.

## Results

One P-core, on AC power, code at commit `5907403`. The table shows the middle of three
runs' medians. "Between runs" is how far those three medians were apart, and "within a run"
is the largest gap between the fastest and slowest sample in any run.

| n | GFLOP/s | Between runs | Within a run |
|---:|---:|---:|---:|
| 64 | 7.11 | 1.4% | 3.8% |
| 127 | 6.75 | 1.5% | 2.0% |
| 128 | 6.38 | 1.0% | 2.0% |
| 255 | 5.98 | 0.4% | 1.7% |
| 256 | 3.68 | 4.5% | 18.3% |
| 511 | 5.11 | 1.0% | 2.5% |
| 512 | 2.61 | 0.4% | 5.4% |
| 1023 | 4.85 | 1.0% | 2.2% |
| 1024 | 0.78 | 0.5% | 3.0% |

Sources, all in `results/`:
- `2026-12-24-092148-5907403.csv`
- `2026-12-24-092242-5907403.csv`
- `2026-12-24-092337-5907403.csv`

There is no speedup to report, because naive is the only version so far.

**Power-of-two sizes really are worse.** At n = 1024 naive runs about 6 times slower than at
n = 1023, for almost the same amount of work. The gap grows with size, as expected if fewer
and fewer L1 sets are in use: a column of B is spread over 8 sets at n = 128, 4 at 256, 2 at
512 and 1 at 1024. The extra drop at 1024 is probably the L2 cache running into the same
problem. We have not measured cache misses directly, so this explanation fits the numbers but
is not proven.

## What surprised us

**GCC vectorized part of the loop.** We expected none of it to be.

**Speed depends on where the matrices land in memory.** At n = 256, runs of the first
benchmark version disagreed by about 9% while each one looked steady on its own. The
operating system gives a program scattered 4 KB pages of physical memory, and an unlucky set
of pages compete for the same cache slots. Reusing the same matrices made the variation
disappear, and so, mostly, did 2 MB pages. The benchmark now uses fresh matrices for every
sample. That is why n = 256 shows a wide spread within a run, but a steady median.
