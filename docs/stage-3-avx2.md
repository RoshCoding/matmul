# Stage 3: hand-written AVX2

## The idea

Stage 2 left its innermost routine, the micro-kernel, to the compiler. Stage 3 writes that routine by
hand with AVX2 instructions. Blocking, packing and block sizes stay exactly the same, so the
difference shows **how much hand-written code adds over what the compiler already does**.

Nothing changes in the answers: in a separate check of 2,744 matrix shapes, the results were identical
to Stage 2, down to the last bit.

## AVX2 in two minutes

A normal instruction multiplies two numbers. An **AVX2** instruction multiplies eight pairs at once.
This is called **SIMD**: single instruction, multiple data.

- A **register** is a storage slot inside the CPU core. AVX2 has 16 of them, and each holds 8 floats.
  Working in registers is much faster than going to memory, even to the cache.
- **FMA**, fused multiply-add, calculates `x * y + z` in one instruction. This is the operation that
  matrix multiplication is made of.
- An **intrinsic** is a C function that stands for one CPU instruction, such as `_mm256_fmadd_ps`. The
  names are long but regular: `_mm256` means 256 bits (8 floats), and `ps` means float32 values.

These are all the ones the kernel uses:

| Intrinsic | What it does |
|---|---|
| `_mm256_setzero_ps()` | Fills a register with zeros |
| `_mm256_load_ps(p)` | Loads 8 floats from aligned memory |
| `_mm256_loadu_ps(p)` | The same, from memory with any alignment |
| `_mm256_broadcast_ss(p)` | Loads one float and copies it into all 8 positions |
| `_mm256_fmadd_ps(x, y, z)` | Calculates `x * y + z` for 8 positions at once |
| `_mm256_add_ps(x, y)` | Adds 8 pairs |
| `_mm256_storeu_ps(p, x)` | Stores 8 floats to memory with any alignment |
| `_mm_prefetch(p, ...)` | Asks the CPU to bring a cache line closer, before it is needed |

## The micro-kernel, step by step

The code is `micro_kernel` in `src/stage3_avx2.c`. It multiplies a strip of A (6 rows) by a strip of B
(16 columns), and adds the result to a 6 x 16 tile of C.

### Every register has a job

```
               16 columns of the tile
            |  columns 0-7  | columns 8-15  |
    row 0   |      s00      |      s01      |
    row 1   |      s10      |      s11      |
    row 2   |      s20      |      s21      |   12 registers: running sums
    row 3   |      s30      |      s31      |
    row 4   |      s40      |      s41      |
    row 5   |      s50      |      s51      |

    b0, b1:  the current 16 values of B          2 registers
    x, y:    values of A, each copied 8 times    2 registers
                                                 ------------
                                                 16 in total
```

That is why the tile is 6 x 16. A larger one would not fit, and some sums would have to go through
memory.

### One step of the loop

Each step adds one column of A times one row of B to the whole tile.

**1. Load 16 values of B** into two registers. The packed strip is always aligned.

```c
const __m256 b0 = _mm256_load_ps(b);
const __m256 b1 = _mm256_load_ps(b + 8);
```

**2. Take the first two values of A**, one for row 0 and one for row 1, and copy each into a whole
register.

```c
__m256 x = _mm256_broadcast_ss(a);
__m256 y = _mm256_broadcast_ss(a + 1);
```

**3. Multiply and add.** Row 0 uses `x`, and row 1 uses `y`. Each line does 8 multiplications and 8
additions.

```c
s00 = _mm256_fmadd_ps(x, b0, s00);
s01 = _mm256_fmadd_ps(x, b1, s01);
s10 = _mm256_fmadd_ps(y, b0, s10);
s11 = _mm256_fmadd_ps(y, b1, s11);
```

**4. Do the same for rows 2-3 and 4-5**, reusing `x` and `y`. That is how two registers are enough for
six values of A.

**5. Move on** to the next column of A and the next row of B.

One step takes 12 FMA instructions, which is 192 operations. The loop runs up to 256 steps for each
tile, and **no sum touches memory until the end**.

### Why 12 sums is also a good number for speed

This core reportedly has two FMA units, and each result takes 4 clock cycles to arrive. A sum cannot be
used again until its last result is there. To keep both units busy all the time, at least 2 x 4 = 8
separate sums are needed. With 12, there is always one ready.

### Finishing a tile

- **Full tile:** the sums are added straight into C. Stage 2 wrote them to a temporary tile first.
- **At the edges:** part of the tile lies outside C. The micro-kernel then writes to a temporary tile,
  and only the part that belongs to C is added.

C belongs to the caller and can start at any address, so this part uses the instructions for any
alignment.

## CPUs without AVX2

The code is chosen when it is compiled. If the CPU has no AVX2 or no FMA, this version **falls back to
Stage 2**, so the project still builds and gives correct answers. The benchmark then prints a note and
marks the run as not reportable, so that nobody takes its numbers for AVX2 results.

## Tuning

Four variants were chosen before measuring, and nothing else was tried. The rule was to keep a change
only if it is faster by more than the noise at most sizes, and slower at none. These are medians of nine
rounds in GFLOP/s, from a separate test that is not saved in `results/`:

| Variant | n = 64 | 255 | 512 | 1023 | 2048 | Kept? |
|---|---:|---:|---:|---:|---:|---|
| Basic, as described above | 96.3 | 122.1 | 127.3 | 126.4 | 128.5 | |
| Four steps per loop iteration | 91.6 | 99.7 | 103.7 | 102.4 | 103.8 | No |
| Prefetching C | 96.7 | 122.0 | 127.3 | 127.2 | 129.9 | No |
| **Prefetching A** | 96.8 | 124.5 | 129.6 | 128.8 | 130.4 | **Yes** |

Prefetching A gains only 1.5-2% from n = 255 up. It was kept because it was faster in 33 of 36 rounds at
those sizes.

## Results

One P-core, on AC power, code at commit `74058ef`. All four versions were measured in the same three
runs. Speeds are the middle of the three medians, in GFLOP/s.

| n | naive | reorder | blocked | avx2 | vs naive | vs blocked |
|---:|---:|---:|---:|---:|---:|---:|
| 64 | 7.09 | 55.7 | 88.7 | 98.6 | 13.9x | 1.11x |
| 127 | 6.76 | 36.4 | 92.3 | 110.6 | 16.4x | 1.20x |
| 128 | 6.34 | 54.0 | 95.2 | 113.2 | 17.8x | 1.19x |
| 255 | 5.95 | 37.8 | 100.8 | 126.0 | 21.2x | 1.25x |
| 256 | 3.69 | 51.6 | 103.6 | 127.5 | 34.5x | 1.23x |
| 511 | 5.10 | 38.3 | 104.5 | 130.2 | 25.5x | 1.25x |
| 512 | 2.72 | 52.2 | 106.0 | 131.5 | 48.3x | 1.24x |
| 1023 | 4.80 | 25.6 | 104.6 | 129.5 | 27.0x | 1.24x |
| 1024 | 0.78 | 26.2 | 105.0 | 131.7 | 170x | 1.25x |
| 2047 | not run | 22.8 | 101.3 | 128.7 | - | 1.27x |
| 2048 | not run | 22.3 | 105.1 | 131.4 | - | 1.25x |

For this version, the three runs agree within 2.4% at every size.

Sources, all in `results/`, compared with `bench/compare.py`:
- `2026-12-24-183521-74058ef.csv`
- `2026-12-24-183702-74058ef.csv`
- `2026-12-24-183843-74058ef.csv`

**Hand-written code is 1.11 to 1.27 times faster than the compiler's version.** The gain is smallest at
n = 64, where packing and edge tiles take a larger share of the time.

**Read the 170x with care.** Naive is unusually slow at n = 1024, as the Stage 0 document explains. At
n = 1023 the figure is 27.0x, and this version runs at almost the same speed at both sizes.

**One core has little left to give.** A separate test, not saved in `results/`, compared:

| | GFLOP/s |
|---|---:|
| Fused multiply-add only, no memory access | about 144 |
| This micro-kernel by itself, data in L1 | about 141 |
| Stage 2's micro-kernel by itself | about 114 |

## Predictions, checked

These were written down before measuring.

| Prediction | Result |
|---|---|
| The micro-kernel by itself reaches 130-140 GFLOP/s | Slightly low: about 141 |
| The whole multiply gains 10-20% over Stage 2 from n = 256 up | **Wrong**: it gains 23-27% |
| The gain is smaller at n = 64 | Correct: 11% |
| Unrolling and prefetching bring little or nothing | Half right: prefetching gains 2% at most, but unrolling **loses** up to 19% |

## What surprised us

**Unrolling made it much slower.** Doing four steps per loop iteration is a common optimization, and the
BLIS library does it in its assembly code for AVX2. Here, GCC rearranged the longer loop, ran out of
registers and kept moving some of the sums to memory and back. The code asks for registers, but the
compiler still decides.

**The benchmark had a hidden flaw.** Every call allocates its packing buffers. Around n = 256, the system
sometimes handed out fresh memory each time, which costs a page fault for every 4 KB. That took up to a
fifth of the speed, and whether it happened depended on what had run earlier in the same process. The
benchmark now keeps freed memory, so the order no longer matters. Stage 2's published results were not
affected.

**Other programs matter.** A first set of runs was made while the laptop was in use, and all versions
were 1-5% slower. Those runs were replaced by the ones above.

## What is still slow

Very little, on one core. The whole multiply runs at about 90% of the core's limit, and most of the rest
goes to packing and moving data. The next big step is Stage 4: using several cores at once.
