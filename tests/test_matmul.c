/*
 * Correctness tests for every registered version.
 *
 * Every version must give the hand-worked answers, agree with a double-precision
 * multiply done here, and agree with naive.
 *
 * The test program also checks itself: deliberately wrong multiplies must be rejected.
 * It checks the registry too, so that no version can quietly drop out of testing.
 *
 * This file is locked. See docs/testing.md before changing it.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "matmul.h"

/* Number of src/stage*.c files, given by the build. Each must be registered. */
#ifndef STAGE_FILES
#error "build with -DSTAGE_FILES=<number of src/stage*.c files>"
#endif

#define PAD 5
#define C_PADDING_MARK 12345.0f

enum input_kind { INTEGERS, RANDOM };
enum reference { VS_NAIVE = 1, VS_DOUBLE = 2, VS_BOTH = 3 };

struct shape { size_t m, n, k; };

static const uint64_t SEED = 20240607;
static uint64_t rng_state;

/* xorshift64*: small, fast and identical on every run. */
static uint32_t rng_next(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint32_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static float rng_value(enum input_kind kind)
{
    if (kind == INTEGERS)
        return (float)((int)(rng_next() % 17) - 8);          /* -8 .. 8 */
    return (float)(rng_next() / 4294967295.0 * 2.0 - 1.0);   /* [-1, 1] */
}

static void *xmalloc(size_t bytes)
{
    void *p = malloc(bytes ? bytes : 1);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(2);
    }
    return p;
}

/* `lead` extra floats come before the matrix, to shift it off its natural alignment. */
static float *make_matrix(size_t rows, size_t cols, size_t ld, size_t lead,
                          enum input_kind kind, float padding)
{
    float *x = xmalloc((lead + rows * ld) * sizeof *x);
    for (size_t i = 0; i < lead; i++)
        x[i] = padding;
    for (size_t i = 0; i < rows; i++)
        for (size_t j = 0; j < ld; j++)
            x[lead + i * ld + j] = j < cols ? rng_value(kind) : padding;
    return x;
}

static float *copy_matrix(const float *x, size_t count)
{
    float *y = xmalloc(count * sizeof *y);
    memcpy(y, x, count * sizeof *y);
    return y;
}

/* Error bound factor for n float32 roundings: n*u / (1 - n*u), u = 2^-24. */
static double gamma_f32(size_t n)
{
    double nu = (double)n * 0x1p-24;
    return nu / (1.0 - nu);
}

/*
 * Runs one version on one input and checks the result. Returns true if it is right.
 *
 * INTEGERS: every partial sum stays below 2^24, so float32 is exact in any summation
 * order, with or without FMA. The result must equal the reference.
 *
 * RANDOM: a float32 result may be off by gamma(k+1) * (|C0| + |A||B|) from the true
 * answer, so two float32 results may differ by twice that.
 *
 * pad = 0 packs the rows tightly, so the sanitizer build catches any access past the
 * end. pad > 0 gives A, B and C three different strides, so mixing them up is caught,
 * and also misaligns all three.
 */
static bool check_case(const char *name, matmul_fn fn, struct shape s, size_t pad,
                       enum input_kind kind, enum reference ref, bool quiet)
{
    const size_t m = s.m, n = s.n, k = s.k;
    const size_t lda = k + pad, ldb = n + 2 * pad, ldc = n + 3 * pad;
    const size_t lead = pad ? 1 : 0;
    const size_t a_count = lead + m * lda, b_count = lead + k * ldb, c_count = lead + m * ldc;

    /* NaN padding in A and B: a stray read spoils the result. */
    float *A_mem = make_matrix(m, k, lda, lead, kind, NAN);
    float *B_mem = make_matrix(k, n, ldb, lead, kind, NAN);
    float *C0_mem = make_matrix(m, n, ldc, lead, kind, C_PADDING_MARK);
    float *A_copy = copy_matrix(A_mem, a_count);
    float *B_copy = copy_matrix(B_mem, b_count);
    float *C_mem = copy_matrix(C0_mem, c_count);
    float *C_naive_mem = copy_matrix(C0_mem, c_count);

    const float *A = A_mem + lead, *B = B_mem + lead, *C0 = C0_mem + lead;
    const float *A_before = A_copy + lead, *B_before = B_copy + lead;
    float *C = C_mem + lead, *C_naive = C_naive_mem + lead;

    fn(m, n, k, A, lda, B, ldb, C, ldc);
    if (ref & VS_NAIVE)
        matmul_naive(m, n, k, A, lda, B, ldb, C_naive, ldc);

    const char *problem = NULL;
    char detail[200] = "";

    /* One row of the double-precision answer, and of |C0| + |A||B|. */
    double *exact_row = xmalloc(n * sizeof *exact_row);
    double *magnitude_row = xmalloc(n * sizeof *magnitude_row);

    for (size_t i = 0; i < m && !problem; i++) {
        for (size_t j = 0; j < n; j++) {
            exact_row[j] = C0[i * ldc + j];
            magnitude_row[j] = fabs(exact_row[j]);
        }
        for (size_t p = 0; p < k; p++) {
            const double a = A_before[i * lda + p];
            const float *b = B_before + p * ldb;
            for (size_t j = 0; j < n; j++) {
                exact_row[j] += a * b[j];
                magnitude_row[j] += fabs(a * b[j]);
            }
        }
        for (size_t j = 0; j < n && !problem; j++) {
            double exact = exact_row[j], magnitude = magnitude_row[j];
            double got = C[i * ldc + j];
            double naive = C_naive[i * ldc + j];
            double allowed = kind == RANDOM ? gamma_f32(k + 1) * magnitude : 0;
            /* Written so that NaN counts as wrong. */
            if ((ref & VS_DOUBLE) && !(fabs(got - exact) <= allowed)) {
                problem = "wrong value";
                snprintf(detail, sizeof detail, " at C[%zu][%zu]: got %.9g, but double precision"
                         " gives %.9g, allowed difference %.3g", i, j, got, exact, allowed);
            } else if ((ref & VS_NAIVE) && !(fabs(got - naive) <= 2 * allowed)) {
                problem = "wrong value";
                snprintf(detail, sizeof detail, " at C[%zu][%zu]: got %.9g, but naive"
                         " gives %.9g, allowed difference %.3g", i, j, got, naive, 2 * allowed);
            }
        }
        for (size_t j = n; j < ldc && !problem; j++) {
            if (C[i * ldc + j] != C_PADDING_MARK) {
                problem = "wrote to C's padding";
                snprintf(detail, sizeof detail, " at row %zu, column %zu", i, j);
            }
        }
    }
    if (!problem && lead && C_mem[0] != C_PADDING_MARK)
        problem = "wrote before the start of C";
    if (!problem && memcmp(A_mem, A_copy, a_count * sizeof *A_mem) != 0)
        problem = "modified A";
    if (!problem && memcmp(B_mem, B_copy, b_count * sizeof *B_mem) != 0)
        problem = "modified B";

    if (problem && !quiet)
        printf("FAIL %s: %s%s\n"
               "     m=%zu n=%zu k=%zu lda=%zu ldb=%zu ldc=%zu, %s input, seed %llu\n",
               name, problem, detail, m, n, k, lda, ldb, ldc,
               kind == INTEGERS ? "integer" : "random", (unsigned long long)SEED);

    free(A_mem); free(B_mem); free(C0_mem); free(A_copy); free(B_copy);
    free(C_mem); free(C_naive_mem); free(exact_row); free(magnitude_row);
    return problem == NULL;
}

/* Answers worked out by hand, so they do not depend on any other code here. */
static bool check_known_answers(const char *name, matmul_fn fn)
{
    bool ok = true;

    const float a[] = { 1, 2, 3, 4 };
    const float b[] = { 5, 6, 7, 8 };
    float c[] = { 100, 0, 0, 0 };
    const float want[] = { 119, 22, 43, 50 };
    fn(2, 2, 2, a, 2, b, 2, c, 2);
    ok &= memcmp(c, want, sizeof c) == 0;

    /* 2x3 times 3x1: 1*1 + 2*0 + 3*(-1) = -2 and 4*1 + 5*0 + 6*(-1) = -2 */
    const float d[] = { 1, 2, 3, 4, 5, 6 };
    const float e[] = { 1, 0, -1 };
    float f[] = { 0, 10 };
    const float want_f[] = { -2, 8 };
    fn(2, 1, 3, d, 3, e, 1, f, 1);
    ok &= memcmp(f, want_f, sizeof f) == 0;

    const float identity[] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    const float g[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    float h[9] = { 0 };
    fn(3, 3, 3, identity, 3, g, 3, h, 3);
    ok &= memcmp(h, g, sizeof h) == 0;

    /* A zero dimension leaves C unchanged. */
    float z[] = { 1, 2, 3, 4 };
    const float want_z[] = { 1, 2, 3, 4 };
    fn(0, 2, 2, a, 2, b, 2, z, 2);
    fn(2, 0, 2, a, 2, b, 2, z, 2);
    fn(2, 2, 0, a, 2, b, 2, z, 2);
    ok &= memcmp(z, want_z, sizeof z) == 0;

    if (!ok)
        printf("FAIL %s: known answers\n", name);
    return ok;
}

/*
 * Infinity and NaN must travel through as they do in naive. This catches a version that
 * skips zeros in A (0 * infinity must give NaN), and any use of -ffast-math.
 */
static bool check_special_values(const char *name, matmul_fn fn, bool quiet)
{
    enum { M = 9, N = 19, K = 11 };
    float A[M * K], B[K * N], C[M * N], want[M * N];
    bool ok = true;

    for (int round = 0; round < 20; round++) {
        for (int i = 0; i < M * K; i++)
            A[i] = rng_next() % 4 == 0 ? 0.0f : rng_value(INTEGERS);
        for (int i = 0; i < K * N; i++)
            B[i] = rng_value(INTEGERS);
        for (int i = 0; i < M * N; i++)
            C[i] = want[i] = rng_value(INTEGERS);
        B[rng_next() % (K * N)] = INFINITY;
        B[rng_next() % (K * N)] = -INFINITY;
        A[rng_next() % (M * K)] = NAN;

        fn(M, N, K, A, K, B, N, C, N);
        for (int i = 0; i < M; i++)
            for (int j = 0; j < N; j++) {
                double exact = want[i * N + j];
                for (int p = 0; p < K; p++)
                    exact += (double)A[i * K + p] * B[p * N + j];
                double got = C[i * N + j];
                if (isnan(exact) ? !isnan(got) : got != exact)
                    ok = false;
            }
    }
    if (!ok && !quiet)
        printf("FAIL %s: infinity or NaN handled differently from the definition\n", name);
    return ok;
}

/* Every combination of these: single rows, and sizes around vector and register widths. */
static const size_t DIMS[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 15, 16, 17, 24, 25, 31, 33 };
#define NDIMS (sizeof DIMS / sizeof DIMS[0])

/* One dimension at a time takes these: just below, at and above likely block sizes. */
static const size_t EDGES[] = {
    47, 48, 49, 63, 64, 65, 71, 72, 73, 95, 96, 97, 119, 120, 121, 127, 128, 129,
    143, 144, 145, 191, 192, 193, 239, 240, 241, 255, 256, 257, 319, 320, 321,
    383, 384, 385, 511, 512, 513, 767, 768, 769, 1023, 1024, 1025,
    2047, 2048, 2049, 3071, 3072, 3073, 4079, 4080, 4081, 4095, 4096, 4097,
};
#define NEDGES (sizeof EDGES / sizeof EDGES[0])

/* Several dimensions large at once, so that more than one block is needed in each. */
static const struct shape LARGE[] = {
    { 128, 128, 128 }, { 255, 256, 257 }, { 200, 100, 300 }, { 129, 385, 257 },
    { 290, 130, 520 }, { 37, 2100, 270 }, { 150, 300, 600 },
    { 1, 500, 500 }, { 500, 1, 500 }, { 500, 500, 1 },
};
#define NLARGE (sizeof LARGE / sizeof LARGE[0])

static bool check_shape(const char *name, matmul_fn fn, struct shape s, size_t *cases)
{
    /* Comparing naive with itself would prove nothing. */
    enum reference ref = fn == matmul_naive ? VS_DOUBLE : VS_BOTH;
    bool ok = true;
    for (size_t pad = 0; pad <= PAD; pad += PAD) {
        for (int kind = INTEGERS; kind <= RANDOM; kind++) {
            ok &= check_case(name, fn, s, pad, kind, ref, false);
            ++*cases;
        }
    }
    return ok;
}

static bool check_version(const struct matmul_version *v)
{
    size_t cases = 0;
    size_t failures = 0;

    rng_state = SEED;
    if (!check_known_answers(v->name, v->fn))
        failures++;
    if (!check_special_values(v->name, v->fn, false))
        failures++;

    /* Stop after a few failures; the first ones say enough. */
    for (size_t a = 0; a < NDIMS && failures < 5; a++)
        for (size_t b = 0; b < NDIMS && failures < 5; b++)
            for (size_t c = 0; c < NDIMS && failures < 5; c++)
                if (!check_shape(v->name, v->fn, (struct shape){ DIMS[a], DIMS[b], DIMS[c] }, &cases))
                    failures++;
    for (size_t i = 0; i < NEDGES && failures < 5; i++) {
        const size_t e = EDGES[i];
        const struct shape shapes[] = { { e, 17, 13 }, { 13, e, 17 }, { 17, 13, e } };
        for (int s = 0; s < 3; s++)
            if (!check_shape(v->name, v->fn, shapes[s], &cases))
                failures++;
    }
    for (size_t i = 0; i < NLARGE && failures < 5; i++)
        if (!check_shape(v->name, v->fn, LARGE[i], &cases))
            failures++;

    printf("%s %s: known answers, special values and %zu cases\n", failures ? "FAIL" : "PASS", v->name, cases);
    return failures == 0;
}

/* --- Self-check: multiplies with one deliberate mistake each. --- */

enum mistake {
    SKIPS_LAST_K, OVERWRITES_C, READS_A_PADDING, WRITES_C_PADDING, USES_LDB_FOR_C,
    SKIPS_ZEROS_IN_A, WRITES_BEFORE_C,
    MISTAKE_COUNT
};
static const char *const MISTAKE_NAMES[] = {
    "skips the last k step", "overwrites C instead of adding",
    "reads A's padding", "writes C's padding", "uses B's stride for C",
    "skips zeros in A", "writes before the start of C",
};
static enum mistake mistake;

static void matmul_wrong(size_t m, size_t n, size_t k,
                         const float *restrict A, size_t lda,
                         const float *restrict B, size_t ldb,
                         float *restrict C, size_t ldc)
{
    size_t steps = mistake == SKIPS_LAST_K ? k - 1 : k;
    if (mistake == USES_LDB_FOR_C)
        ldc = ldb;   /* smaller than ldc here, so it stays inside the allocation */
    for (size_t i = 0; i < m; i++) {
        for (size_t j = 0; j < n; j++) {
            float sum = mistake == OVERWRITES_C ? 0.0f : C[i * ldc + j];
            for (size_t p = 0; p < steps; p++)
                if (mistake != SKIPS_ZEROS_IN_A || A[i * lda + p] != 0.0f)
                    sum += A[i * lda + p] * B[p * ldb + j];
            if (mistake == READS_A_PADDING)
                sum += A[i * lda + k];
            C[i * ldc + j] = sum;
        }
        if (mistake == WRITES_C_PADDING)
            C[i * ldc + n] = 0.0f;
    }
    if (mistake == WRITES_BEFORE_C)
        *(C - 1) = 0.0f;
}

static bool self_check(void)
{
    bool ok = true;
    /* Always padded, so the padding mistakes stay inside the allocation. */
    const struct shape s = { 17, 9, 33 };

    rng_state = SEED;
    for (int i = 0; i < MISTAKE_COUNT; i++) {
        mistake = (enum mistake)i;
        bool caught = true;
        if (mistake == SKIPS_ZEROS_IN_A) {
            caught = !check_special_values("wrong", matmul_wrong, true);
        } else {
            /* Each kind of input and each reference must catch it by itself. */
            for (int kind = INTEGERS; kind <= RANDOM; kind++)
                for (int ref = VS_NAIVE; ref <= VS_DOUBLE; ref++)
                    caught &= !check_case("wrong", matmul_wrong, s, PAD, kind, ref, true);
        }
        printf("%s self-check: multiply that %s is %s\n", caught ? "PASS" : "FAIL",
               MISTAKE_NAMES[i], caught ? "rejected" : "NOT rejected");
        ok &= caught;
    }
    return ok;
}

/* --- Registry: entry 0 is naive, stages run 0, 1, 2... and no stage file is left out. --- */

static bool check_registry(void)
{
    bool ok = matmul_version_count > 0 && matmul_versions[0].fn == matmul_naive;
    int last = -1;
    for (size_t i = 0; i < matmul_version_count; i++) {
        int stage = matmul_versions[i].stage;
        ok &= stage == last || stage == last + 1;
        last = stage;
        for (size_t j = 0; j < i; j++)
            ok &= matmul_versions[i].fn != matmul_versions[j].fn
                  && strcmp(matmul_versions[i].name, matmul_versions[j].name) != 0;
    }
    ok &= last + 1 == STAGE_FILES;
    printf("%s registry: %zu versions, stages 0 to %d, %d stage files\n",
           ok ? "PASS" : "FAIL", matmul_version_count, last, STAGE_FILES);
    return ok;
}

int main(void)
{
    bool ok = check_registry();
    ok &= self_check();
    for (size_t i = 0; i < matmul_version_count; i++)
        ok &= check_version(&matmul_versions[i]);
    puts(ok ? "All tests passed." : "TESTS FAILED.");
    return ok ? 0 : 1;
}
