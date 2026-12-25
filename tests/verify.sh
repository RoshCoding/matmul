#!/usr/bin/env bash
#
# Runs every accuracy check and reports PASS or FAIL. It changes nothing in the repo and
# measures no speeds.
#
#   tests/verify.sh [REPO_DIR]        CC=clang tests/verify.sh
#
# The last line is always "RESULT: PASS" or "RESULT: FAIL ...", and the exit status is 0
# only for PASS.
#
# This file is locked, like the tests. See docs/testing.md before changing it.

set -u
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
unset MATMUL_COMMIT MATMUL_DIRTY MAKEFLAGS

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "${1:-.}" && pwd) || exit 2
cc=${CC:-gcc}

# Must be the flags in the Makefile, so that what is tested is what gets benchmarked.
flags="-O3 -march=native -std=gnu11 -ffp-contract=fast -Wall -Wextra"
sanitize="-g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"

# Cache block sizes so small that even small matrices need several blocks in every
# direction. Mistakes that need two boundaries at once would otherwise need huge matrices.
tiny_blocks="-DMATMUL_MC=12 -DMATMUL_KC=5 -DMATMUL_NC=32"

# Builds as if for an x86-64 CPU without AVX2 and FMA, where hand-written SIMD must fall back
# to plain C. Machines that run this script normally have both, so it would go untested.
no_avx2="-mno-avx2 -mno-fma"

cd "$repo" || exit 2
if [ ! -f src/versions.c ]; then
    echo "$repo is not the matmul repo"
    echo "RESULT: FAIL (wrong folder)"
    exit 2
fi
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
stage_files=$(find src -name 'stage*.c' | wc -l)
failed=""

# The list of fingerprints is the one next to this script. When the script runs from its
# approved copy outside the repo, that list is out of reach of anyone editing the repo.
check_lock() {
    local ok=0 file
    cmp "$here/tests.sha256" tests/tests.sha256 || ok=1
    sha256sum --check --strict --quiet "$here/tests.sha256" || ok=1
    while read -r file; do
        [ "$file" = tests/tests.sha256 ] && continue
        cut -c67- "$here/tests.sha256" | grep -qxF "$file" || { echo "not in the approved list: $file"; ok=1; }
    done < <(find tests -type f)
    return $ok
}

check_flags() {
    local ok=0
    grep -qxF "CFLAGS := $flags" Makefile || { echo "Makefile CFLAGS are not: $flags"; ok=1; }
    [ "$(grep -cE '^[^#]*\bCFLAGS *[:+?]?=' Makefile)" = 1 ] || { echo "CFLAGS is set more than once"; ok=1; }
    if grep -rnE 'pragma +(GCC|clang) +(optimize|fp)|__attribute__.*optimize|pragma +STDC' src; then
        echo "source files must not change the compiler's floating-point or optimization settings"
        ok=1
    fi
    return $ok
}

# A blocked kernel (stages 2 to 4) with fixed sizes would make the tiny-block run meaningless.
check_block_overrides() {
    local ok=0 file name
    for file in src/stage[2-4]_*.c; do
        [ -e "$file" ] || continue
        for name in MATMUL_MC MATMUL_KC MATMUL_NC; do
            grep -qE "^#ifndef $name\$" "$file" || { echo "$file does not let the build set $name"; ok=1; }
        done
    done
    return $ok
}

# shellcheck disable=SC2086  # flags are meant to split into words
build_tests() { $cc $flags -Werror "$@" -DSTAGE_FILES="$stage_files" -Isrc src/*.c tests/test_matmul.c -lm; }
# shellcheck disable=SC2086
build_bench() { $cc $flags -Werror "$@" -Isrc src/*.c bench/bench.c -lm; }

# The Makefile must work too. Everything it builds goes to the temporary folder.
check_make() { make --no-print-directory CC="$cc" BUILD="$tmp/make" all; }

# Only checks that the benchmark runs and records every version. Its speeds mean nothing here.
check_bench() {
    local versions rows
    mkdir -p "$tmp/results"
    "$tmp/bench" --allow-battery --size 65 --out-dir "$tmp/results" || return 1
    versions=$(grep -cE '^ *\{ *\.name' src/versions.c)
    rows=$(cat "$tmp"/results/*.csv | grep -cE ',65,65,65,.*,no$')
    [ "$rows" = "$versions" ] || { echo "$versions versions, but $rows result rows"; return 1; }
}

step() {
    local name=$1 start=$SECONDS
    shift
    if "$@" > "$tmp/log" 2>&1; then
        echo "PASS  $name ($((SECONDS - start))s)"
    else
        echo "FAIL  $name ($((SECONDS - start))s)"
        tail -n 40 "$tmp/log" | sed 's/^/      /'
        failed="$failed, $name"
    fi
}

echo "Verifying with: $($cc --version | head -n 1)"
case $here in
    "$repo"/*) echo "Lock: fingerprints from the repo itself" ;;
    *)         echo "Lock: approved fingerprints from outside the repo" ;;
esac

step "test files match the approved versions" check_lock
step "compiler flags"                          check_flags
step "build without warnings"                  build_tests -o "$tmp/test"
step "accuracy tests"                          "$tmp/test"
# shellcheck disable=SC2086
step "sanitizer build"                         build_tests $sanitize -o "$tmp/test_san"
step "accuracy tests with sanitizers"          "$tmp/test_san"
step "block sizes can be overridden"           check_block_overrides
# shellcheck disable=SC2086
step "tiny-block sanitizer build"              build_tests $sanitize $tiny_blocks -o "$tmp/test_tiny"
step "accuracy tests with tiny blocks"         "$tmp/test_tiny"
if [ "$(uname -m)" = x86_64 ]; then
    # shellcheck disable=SC2086
    step "build without AVX2"                  build_tests $no_avx2 -o "$tmp/test_no_avx2"
    step "accuracy tests without AVX2"         "$tmp/test_no_avx2"
fi
# shellcheck disable=SC2086
step "benchmark build with sanitizers"         build_bench $sanitize -o "$tmp/bench"
step "benchmark program runs"                  check_bench
step "comparison script"                       python3 tests/test_compare.py
step "make builds everything"                  check_make

if [ -n "$failed" ]; then
    echo "RESULT: FAIL (${failed#, })"
    exit 1
fi
echo "RESULT: PASS"
