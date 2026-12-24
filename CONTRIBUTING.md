# Contributing

## Before you send a change

**`tests/verify.sh` must end with `RESULT: PASS`.** It takes about 20 seconds.
[docs/testing.md](docs/testing.md) explains what it checks. GitHub runs it again on every pull
request, with both GCC and Clang.

## Ground rules

- **Old versions stay.** Never delete, replace or speed up an earlier stage. A new idea is a new
  file.
- **One idea per stage**, so that its effect can be measured separately.
- **Tests are locked.** Do not change them to make code pass. If a test is wrong, open an issue that
  explains why, and wait for approval. The same goes for adding tests.
- **No speedup without a benchmark.** Include the CSV files, and follow
  [docs/benchmarking.md](docs/benchmarking.md).
- **No `-ffast-math`.** It changes results.

## Adding a version

1. Create `src/stageN_name.c` with a function that follows the rules in `src/matmul.h`.
2. Declare the function in `src/matmul.h`.
3. Add one line to the list in `src/versions.c`. The tests and the benchmark pick it up from there.
4. Run `tests/verify.sh`.
5. Commit the code, then run `make bench` three times on AC power.
6. Compare with `python3 bench/compare.py results/*-<commit>.csv`.
7. Write `docs/stage-N-name.md`: the idea, how the code works, why it should help, the results, and
   what surprised you.

## Style

- Comments explain **why**, not what each line does.
- Report results as they are, including slower ones and wrong predictions.
- Keep personal information out of files and commit messages.
