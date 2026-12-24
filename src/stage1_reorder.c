/*
 * Stage 1: the same arithmetic as naive, with the two inner loops swapped (i, p, j).
 *
 * Naive finishes one element of C at a time, which means walking down a column of B.
 * Here each value of A scales a whole row of B, which is added to a whole row of C, so
 * the inner loop only ever moves along rows.
 */
#include "matmul.h"

void matmul_reorder(size_t m, size_t n, size_t k,
                    const float *restrict A, size_t lda,
                    const float *restrict B, size_t ldb,
                    float *restrict C, size_t ldc)
{
    for (size_t i = 0; i < m; i++) {
        for (size_t p = 0; p < k; p++) {
            /* No shortcut when a is 0: that would skip work the other versions do, and
             * lose the NaN that 0 * infinity should give. */
            const float a = A[i * lda + p];
            /* Each j updates a different element of C, so the compiler can vectorize
             * this without reordering any sum. */
            for (size_t j = 0; j < n; j++)
                C[i * ldc + j] += a * B[p * ldb + j];
        }
    }
}
