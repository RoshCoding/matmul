# How correctness is checked

A fast multiply that gives wrong answers is worthless. **Every version must pass every check
below before it is committed.**

## Running the checks

```sh
make test                    # accuracy tests only, a few seconds
tests/verify.sh              # everything, about a minute
CC=clang tests/verify.sh     # everything, built with Clang
```

`tests/verify.sh` changes nothing in the repo and measures no speeds, so it also works on
battery power. Its last line is always `RESULT: PASS`, or `RESULT: FAIL` with the names of the
checks that failed.

## What `verify.sh` checks

| Check | What it catches |
|---|---|
| Test files match their fingerprints | Tests that were changed without approval |
| Compiler flags | Testing one build but benchmarking another; flags that change results |
| Build without warnings | Suspicious code |
| **Accuracy tests** | Wrong answers |
| **Accuracy tests with sanitizers** | Reading or writing outside a matrix, undefined behaviour |
| **Accuracy tests with tiny blocks** | Mistakes where several cache blocks meet |
| **Accuracy tests without AVX2** | A broken fallback for CPUs that lack AVX2 and FMA |
| Benchmark program runs | A broken benchmark, or a version missing from it |
| Comparison script | Wrong speedups, or comparing runs that should not be compared |
| `make` builds everything | A broken Makefile |

## What the accuracy tests check

Each version goes through **20,376 cases**, plus a few special ones:

| Test | What it catches |
|---|---|
| Answers worked out by hand | Basic mistakes |
| **Whole-number inputs must match exactly** | Any wrong, missing or repeated term |
| Random inputs must match within a rounding bound | Errors that only appear with rounding |
| Every combination of 17 small sizes | Mistakes at the edges |
| Sizes just below, at and above 19 larger values, up to 4097 | Mistakes where one block ends and the next begins |
| A different row stride for A, B and C | Using one matrix's stride for another |
| Memory shifted by one float | Assuming aligned memory |
| NaN in the padding of A and B | Reading outside the matrix |
| Marker values around C | Writing outside the matrix |
| Infinity and NaN in the inputs | Shortcuts that skip work |

Results are compared with a **double-precision** multiply inside the test. Every version except
naive is also compared with naive.

**Why whole numbers can match exactly:** float32 represents every whole number up to 2^24
exactly, and the test values are too small to reach that limit. Nothing is rounded, so even one
wrong term shows.

**The rounding bound:** a result may differ from the double-precision answer by at most
`gamma(k+1) * (|C| + |A||B|)`, where `gamma(n) = n*u / (1 - n*u)` and `u = 2^-24`. This is the
standard worst-case bound for a sum of this length. Two float32 results may differ by twice that.

**Why tiny blocks?** From stage 2 on, the kernels cut matrices into blocks. Some mistakes only show
when a matrix crosses several block boundaries at once, which would take huge matrices at the real
block sizes. `verify.sh` therefore builds a second copy with blocks of 12 x 5 x 32, so that even small
matrices cross all of them. Blocked kernels must let the build set `MATMUL_MC`, `MATMUL_KC` and
`MATMUL_NC`, and `verify.sh` checks that they do.

**Why without AVX2?** Hand-written AVX2 code falls back to plain C on CPUs that cannot run it. The
machines that run `verify.sh` normally have AVX2, so without a separate build nobody would notice if the
fallback were broken.

## Who tests the tests?

- **Broken versions must be rejected.** On every run, seven multiplies with one deliberate
  mistake each are tested. If any of them passes, the whole run fails.
- **No version can be left out.** The tests fail if a `src/stage*.c` file is missing from the
  list of versions.

## The test lock

It should never be possible to make bad code pass by quietly weakening a test. These files are
therefore **locked**:

- everything in `tests/`
- `.github/workflows/ci.yml`
- `src/stage0_naive.c`, the reference that other versions are compared with

`tests/tests.sha256` holds a fingerprint of each one, and `verify.sh` fails if any file differs or
an extra file appears in `tests/`.

A list inside the repo could be updated along with the tests. On the maintainer's machine, the
approved list and the script that checks it are therefore **kept outside the repo, where only an
administrator can change them**, and every commit is checked with that copy.

### Changing a test

1. **Explain what is wrong or missing**, before changing anything.
2. A person reviews and approves the idea.
3. Make the change and update the fingerprints:
   ```sh
   sha256sum .github/workflows/ci.yml src/stage0_naive.c tests/test_compare.py \
       tests/test_matmul.c tests/verify.sh > tests/tests.sha256
   ```
4. The person reviews the difference, then approves it on their machine:
   ```sh
   sudo install -D -t /etc/matmul-tests tests/tests.sha256 tests/verify.sh
   ```

**A failing test is not a reason to change the test.** First show that the test is wrong.

## Automatic checks on GitHub

Every push and pull request runs `tests/verify.sh` twice, **once with GCC and once with Clang**.
No speeds are measured there, because shared machines are too unpredictable.

**What this cannot do:** GitHub uses the fingerprints in the repo, so it cannot tell whether a
person approved a change to them. Any change to a locked file in a pull request needs a careful
look.
