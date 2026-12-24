# Stage 1: loop reorder

## The idea

Stage 1 does exactly the same multiplications and additions as naive, in a different order.

Naive finishes one element of C at a time: row `i`, column `j`, then every step `p` of the
dot product. That means walking down a column of B, which jumps to a new cache line at
almost every step.

Swapping the two inner loops gives the order `i`, `p`, `j`. For one value of A, the inner loop
now multiplies a whole **row** of B by it and adds the result to a whole **row** of C:

    C[i][all j] += A[i][p] * B[p][all j]

Each element of C still collects the same terms, just a little at a time.

## How the code works

The kernel is in `src/stage1_reorder.c`. The A value stays fixed during the inner loop, so it
is loaded once. The inner loop reads B and updates C from left to right, one element after the
next.

**Why i-p-j and not p-i-j?** Both have the same inner loop. With `i` outermost, the code keeps
updating one row of C, which stays in the L1 cache.

**Why no shortcut when A is zero?** Skipping those rows would be faster for matrices with many
zeros, but it would not be the same work as the other versions. It would also be wrong when B
holds infinity, since zero times infinity must give NaN.

## Why it should help on this CPU

- **Cache lines are fully used.** A 64-byte line holds 16 floats, and the loop uses all of them
  before moving on. Steady forward reads are also easy for the CPU to fetch ahead of time.
- **Power-of-two sizes stop being special.** Moving along a row spreads over all cache sets,
  where naive's column steps kept landing on the same few.
- **The compiler can use SIMD properly.** Naive adds everything into one sum, and GCC may not
  reorder a float sum. Here each `j` updates a different element of C, so eight can be done at
  once without changing any result.

## What the compiler does with it

`make vec-report` and the generated code show that GCC uses 32-byte vectors, handling eight
floats per instruction, with fused multiply-add. It also combines two steps of the `p` loop, so
each pass adds two rows of B and loads and stores C only once for both.

So this stage measures more than the loop order alone. It measures the loop order plus
everything the compiler can do once the order allows it.

## Results

One P-core, on AC power, code at commit `454b30f`. Both versions were measured in the same three
runs. Speeds are the middle of the three medians, in GFLOP/s.

| n | naive | reorder | Speedup |
|---:|---:|---:|---:|
| 64 | 7.14 | 55.4 | 7.8x |
| 127 | 6.74 | 36.8 | 5.5x |
| 128 | 6.36 | 54.7 | 8.6x |
| 255 | 5.97 | 38.2 | 6.4x |
| 256 | 3.67 | 52.9 | 14.4x |
| 511 | 5.08 | 38.8 | 7.7x |
| 512 | 2.60 | 53.4 | 20.5x |
| 1023 | 4.83 | 25.8 | 5.3x |
| 1024 | 0.77 | 26.1 | 33.8x |
| 2047 | not run | 22.5 | - |
| 2048 | not run | 22.6 | - |

The three runs agree within 4.3% at every size. Naive at n = 256 varies by up to 17% within a
run, for the reason given in the Stage 0 doc.

Sources, all in `results/`, compared with `bench/compare.py`:
- `2026-12-24-092542-454b30f.csv`
- `2026-12-24-092703-454b30f.csv`
- `2026-12-24-092824-454b30f.csv`

**Read the 33.8x with care.** It says as much about how badly naive does at n = 1024 as about
how well this version does. At n = 1023 the speedup is 5.3x, while the reordered version runs at
nearly the same speed at both sizes.

## Predictions, checked

These were written down before measuring.

| Prediction | Result |
|---|---|
| GCC vectorizes the inner loop fully, additions included | Correct |
| The gap between 1023 and 1024 mostly disappears | Correct: 25.8 and 26.1 |
| The wide spread at n = 256 shrinks | Correct: from up to 17% to about 4% |
| Speed drops once B outgrows L2 (near n = 800) and again after L3 (near n = 1770) | Half right: it halves between 512 and 1024, but falls only a little more by 2048 |

## What surprised us

**Odd sizes are now slower than powers of two**, the reverse of naive. At n = 127 the speed is
about a third lower than at n = 128.

The cause is row alignment. At n = 128 every row starts on a 64-byte boundary. At n = 127 each
row starts 4 bytes earlier relative to those boundaries than the one before, so most vector loads
and stores are misaligned and many cross from one cache line into the next.

A separate test, not saved in `results/`, changed only the row stride:

| n | Row stride | GFLOP/s |
|---:|---:|---:|
| 511 | 511 | 39 |
| 511 | 512 | 53 |
| 512 | 512 | 55 |
| 512 | 513 | 39 |

Leftover elements at the end of each row, which do not fill a whole vector, also cost something
at small sizes, but much less.

**Vectorization and cache behaviour matter at different sizes.** In another separate test with
vectorization turned off, this version ran at about 12-14 GFLOP/s at every size tried from 64 to
1024. At n = 64, where everything fits in cache, most of the gain therefore comes from SIMD. At
n = 1024, most of it comes from the loop order.

## What is still slow

Each row of C needs a pass over the whole of B. Once B no longer fits in the L2 cache, it has to
be fetched again from further away for every row, and speed halves. Stage 2 works on blocks small
enough to stay in cache, and copies them into tightly packed, aligned buffers. That should help
with both the drop at large sizes and the penalty at odd ones.
