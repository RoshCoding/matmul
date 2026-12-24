/*
 * Stage 0: the textbook definition. Each C[i][j] is the dot product of row i of A
 * and column j of B.
 *
 * Deliberately unoptimized: this is the reference that later stages are tested and
 * measured against. Do not improve it.
 */
#include "matmul.h"

void matmul_naive(size_t m, size_t n, size_t k,
                  const float *restrict A, size_t lda,
                  const float *restrict B, size_t ldb,
                  float *restrict C, size_t ldc)
{
    for (size_t i = 0; i < m; i++) {
        for (size_t j = 0; j < n; j++) {
            float sum = 0.0f;
            /* A is read along a row, but B is read down a column, so each step
             * jumps ldb floats ahead in memory. */
            for (size_t p = 0; p < k; p++)
                sum += A[i * lda + p] * B[p * ldb + j];
            C[i * ldc + j] += sum;
        }
    }
}
