#ifndef MATMUL_H
#define MATMUL_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Contract shared by every version: C += A * B
 *
 *   A is m x k, B is k x n, C is m x n, all row-major float32.
 *   lda, ldb and ldc are row strides in elements and may exceed the row length.
 *
 * - A and B are never written, and C must not overlap them.
 * - Padding between rows is never read or written.
 * - Any of m, n, k may be 0, which leaves C unchanged.
 * - Callers' pointers need no particular alignment.
 *
 * Same as cblas_sgemm: row-major, no transpose, alpha = 1, beta = 1.
 */
typedef void (*matmul_fn)(size_t m, size_t n, size_t k,
                          const float *restrict A, size_t lda,
                          const float *restrict B, size_t ldb,
                          float *restrict C, size_t ldc);

struct matmul_version {
    const char *name;
    int stage;
    matmul_fn fn;
    size_t max_n;   /* largest size the benchmark runs; 0 means no cap */
    bool threaded;
    const bool *is_fallback;   /* if set and true, this build runs an earlier stage's code */
};

/* Every version ever written, oldest first. Entry 0 is naive, the test reference. */
extern const struct matmul_version matmul_versions[];
extern const size_t matmul_version_count;

void matmul_naive(size_t m, size_t n, size_t k,
                  const float *restrict A, size_t lda,
                  const float *restrict B, size_t ldb,
                  float *restrict C, size_t ldc);

void matmul_reorder(size_t m, size_t n, size_t k,
                    const float *restrict A, size_t lda,
                    const float *restrict B, size_t ldb,
                    float *restrict C, size_t ldc);

void matmul_blocked(size_t m, size_t n, size_t k,
                    const float *restrict A, size_t lda,
                    const float *restrict B, size_t ldb,
                    float *restrict C, size_t ldc);

void matmul_avx2(size_t m, size_t n, size_t k,
                 const float *restrict A, size_t lda,
                 const float *restrict B, size_t ldb,
                 float *restrict C, size_t ldc);

/* True if the build has no AVX2 or no FMA, so that matmul_avx2 runs matmul_blocked. */
extern const bool matmul_avx2_is_fallback;

#endif
