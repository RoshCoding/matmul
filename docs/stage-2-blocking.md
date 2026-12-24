# Stage 2: blocking and packing

## The idea

Stage 1 passes over the whole of B for every row of C. Once B no longer fits in the L2 cache, it
has to be fetched from further away every time, and speed halves.

Stage 2 does the same arithmetic on pieces small enough to stay in cache:

- **Blocking** cuts the matrices into pieces, and finishes with one piece before moving on.
- **Packing** first copies each piece into a small buffer, in exactly the order it will be read.

Copying is extra work. It pays off because each packed piece is used many times.

## How the code works

The kernel is in `src/stage2_blocked.c`. From the outside in:

1. Take a **panel of B**, up to 256 rows by 4,080 columns. Pack it into strips 16 columns wide.
2. Take a **block of A**, up to 144 rows by 256 columns. Pack it into strips 6 rows tall.
3. For each pair of strips, the **micro-kernel** calculates one 6 x 16 **tile**, which is then added
   to C.
4. Repeat for the remaining blocks of A, then for the remaining panels of B.

**Each piece is sized for one level of the cache:**

| Piece | Size | Kept in |
|---|---:|---|
| One strip of B | 16 KB | L1 (48 KB) |
| One block of A | 144 KB | L2 (2.5 MB) |
| One panel of B | 4 MB | L3 (12 MB) |

**Why 6 x 16?** The CPU has 16 vector registers that hold 8 floats each. A 6 x 16 tile needs 12 of
them for its running sums, which leaves 4 for values from A and B.

**What happens at the edges?** Strips that are not full are filled up with zeros, so the
micro-kernel always calculates a whole tile. Only the part that belongs to the matrix is added to C.

**What if there is no memory for the buffers?** The function has no way to report an error, so it
uses the Stage 1 version, which needs none.

## Why it should help on this CPU

- **Data stays close.** The strips being multiplied are already in the L1 and L2 caches.
- **Alignment stops mattering.** The packed buffers are always aligned, whatever the matrix size.
- **C is touched far less often.** Stage 1 loads and stores C once for every two steps of the `p`
  loop. Here the sums stay in registers for up to 256 steps.

## What the compiler does with it

The micro-kernel is plain C, and GCC turns it into nearly what one would write by hand: 32-byte
vectors, fused multiply-add, and the running sums kept in registers. It combines two `p` steps, which
leaves it one register short, so one of the 12 sums goes through memory each time.

## Choosing the block sizes

Eight combinations were timed over three rounds. This separate test is not saved in `results/`.
Speeds are in GFLOP/s, and KC is the depth of a panel:

| KC | MC | n = 512 | 1023 | 1024 | 2048 |
|---:|---:|---:|---:|---:|---:|
| **256** | **144** | **106.7** | **104.5** | **105.6** | **105.6** |
| 256 | 240 | 106.0 | 103.8 | 104.6 | 102.4 |
| 256 | 480 | 98.6 | 103.3 | 104.4 | 99.4 |
| 256 | 960 | 98.1 | 103.4 | 104.8 | 102.4 |
| 384 | 144 | 105.9 | 103.7 | 104.5 | 104.8 |
| 384 | 240 | 105.1 | 102.8 | 103.9 | 103.7 |
| 384 | 480 | 94.2 | 102.4 | 103.9 | 102.8 |
| 384 | 960 | 94.6 | 98.7 | 100.3 | 102.5 |

Several combinations are too close to call, so the smaller blocks were kept. **These sizes suit this
CPU.** On another one the results are just as correct, but other sizes may be faster.

## Results

One P-core, on AC power, code at commit `f1ea536`. All three versions were measured in the same three
runs. Speeds are the middle of the three medians, in GFLOP/s.

| n | naive | reorder | blocked | vs naive | vs reorder |
|---:|---:|---:|---:|---:|---:|
| 64 | 7.10 | 54.9 | 89.1 | 12.5x | 1.6x |
| 127 | 6.72 | 37.1 | 92.5 | 13.8x | 2.5x |
| 128 | 6.33 | 54.9 | 95.8 | 15.1x | 1.7x |
| 255 | 5.99 | 38.6 | 101.6 | 17.0x | 2.6x |
| 256 | 3.62 | 53.0 | 102.4 | 28.3x | 1.9x |
| 511 | 5.06 | 38.8 | 103.9 | 20.5x | 2.7x |
| 512 | 2.61 | 53.4 | 106.5 | 40.7x | 2.0x |
| 1023 | 4.84 | 25.7 | 104.7 | 21.6x | 4.1x |
| 1024 | 0.77 | 26.0 | 106.1 | 137x | 4.1x |
| 2047 | not run | 22.7 | 102.1 | - | 4.5x |
| 2048 | not run | 22.6 | 105.4 | - | 4.7x |

For this version, the three runs agree within 2.3% at every size.

Sources, all in `results/`, compared with `bench/compare.py`:
- `2026-12-24-154652-f1ea536.csv`
- `2026-12-24-154824-f1ea536.csv`
- `2026-12-24-154956-f1ea536.csv`

**Speed no longer falls as matrices grow.** It is about the same at n = 2048 as at n = 512, where
Stage 1 loses more than half.

**Read the 137x with care.** Naive is unusually slow at n = 1024, as the Stage 0 document explains.
At n = 1023 the figure is 21.6x, and this version runs at almost the same speed at both sizes.

## Predictions, checked

These were written down before measuring.

| Prediction | Result |
|---|---|
| Speed stays roughly level from n = 512 to 2048 | Correct: 106 and 105 |
| Odd sizes come close to their power-of-two neighbours | Correct: within 4%, where Stage 1 loses up to a third |
| At n = 64, packing costs more than it saves | **Wrong**: it is 1.6 times faster than Stage 1 |
| The compiler's micro-kernel is well short of what the CPU can do | **Mostly wrong**: see below |

## What surprised us

**It wins even at n = 64.** Everything fits in the L1 cache there, so blocking has nothing to fix.
The likely reason is that the micro-kernel keeps its sums in registers, while Stage 1 keeps loading
and storing C. That saves more than the packing costs.

**Bigger blocks did not help.** This CPU has a much larger L2 cache than the ones these block sizes
are usually chosen for, so we expected a larger MC to do better. None did.

**There is less left to gain than we thought.** Another separate test, also not saved, measured how
fast this core can go at all:

| | GFLOP/s |
|---|---:|
| Fused multiply-add only, no memory access | about 146 |
| The micro-kernel by itself, data in L1 | about 115 |
| The whole multiply | about 105 |

## What is still slow

The micro-kernel reaches about 80% of the core's limit. Stage 3 replaces it with hand-written AVX2.
From the numbers above, we **estimate** that this can gain a quarter at most. The larger step should
come from Stage 4, which uses several cores.
