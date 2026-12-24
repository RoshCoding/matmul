/*
 * Stage 2: cache blocking and packing.
 *
 * Stage 1 passes over all of B for every row of C, which is slow once B no longer fits in
 * cache. Here the matrices are cut into pieces that do fit. Each piece is copied
 * ("packed") into an aligned buffer, in exactly the order it will be read, and reused many
 * times before moving on.
 *
 *   panel of B:  KC rows x NC columns, packed into strips NR columns wide
 *   block of A:  MC rows x KC columns, packed into strips MR rows tall
 *   tile of C:   MR x NR, updated by the micro-kernel from one strip of each
 *
 * The micro-kernel is plain C, vectorized by the compiler.
 */
#include <stdlib.h>
#include <string.h>

#include "matmul.h"

/* A 6 x 16 tile needs 12 of the 16 AVX2 registers, leaving 4 for values from A and B. */
#define MR 6
#define NR 16

/*
 * The build can override these: the tests use tiny blocks to cross every boundary.
 * MC must be a multiple of MR, and NC a multiple of NR.
 */
#ifndef MATMUL_KC
#define MATMUL_KC 256    /* one strip of B is 16 KB, a third of the 48 KB L1 */
#endif
#ifndef MATMUL_MC
#define MATMUL_MC 144    /* the block of A is 144 KB, well inside the 2.5 MB L2 */
#endif
#ifndef MATMUL_NC
#define MATMUL_NC 4080   /* the panel of B is 4 MB, a third of the 12 MB L3 */
#endif

_Static_assert(MATMUL_MC % MR == 0, "MC must be a multiple of MR");
_Static_assert(MATMUL_NC % NR == 0, "NC must be a multiple of NR");

static size_t min_size(size_t a, size_t b)
{
    return a < b ? a : b;
}

static size_t round_up(size_t x, size_t multiple)
{
    return (x + multiple - 1) / multiple * multiple;
}

/*
 * Copies kc rows x nc columns of B into strips NR columns wide. Within a strip, the values
 * run row by row. A last strip that is too narrow is filled up with zeros.
 */
static void pack_b(size_t kc, size_t nc, const float *restrict B, size_t ldb,
                   float *restrict packed)
{
    for (size_t j = 0; j < nc; j += NR) {
        const size_t width = min_size(NR, nc - j);
        for (size_t p = 0; p < kc; p++) {
            memcpy(packed, B + p * ldb + j, width * sizeof *packed);
            for (size_t x = width; x < NR; x++)
                packed[x] = 0.0f;
            packed += NR;
        }
    }
}

/*
 * Copies mc rows x kc columns of A into strips MR rows tall. Within a strip, the values run
 * column by column, because the micro-kernel needs MR values of one column at a time. A
 * last strip that is too short is filled up with zeros.
 */
static void pack_a(size_t mc, size_t kc, const float *restrict A, size_t lda,
                   float *restrict packed)
{
    for (size_t i = 0; i < mc; i += MR) {
        const size_t height = min_size(MR, mc - i);
        for (size_t y = 0; y < height; y++)
            for (size_t p = 0; p < kc; p++)
                packed[p * MR + y] = A[(i + y) * lda + p];
        for (size_t y = height; y < MR; y++)
            for (size_t p = 0; p < kc; p++)
                packed[p * MR + y] = 0.0f;
        packed += MR * kc;
    }
}

/* tile = strip of A (MR x kc) times strip of B (kc x NR). Stage 3 replaces only this. */
static void micro_kernel(size_t kc, const float *restrict a, const float *restrict b,
                         float tile[restrict MR][NR])
{
    float sum[MR][NR] = { { 0.0f } };
    for (size_t p = 0; p < kc; p++) {
        for (size_t i = 0; i < MR; i++)
            for (size_t j = 0; j < NR; j++)
                sum[i][j] += a[i] * b[j];
        a += MR;
        b += NR;
    }
    memcpy(tile, sum, sizeof sum);
}

/* C += packed block of A times packed panel of B. */
static void multiply_block(size_t mc, size_t nc, size_t kc,
                           const float *restrict packed_a, const float *restrict packed_b,
                           float *restrict C, size_t ldc)
{
    for (size_t j = 0; j < nc; j += NR) {
        const size_t width = min_size(NR, nc - j);
        for (size_t i = 0; i < mc; i += MR) {
            const size_t height = min_size(MR, mc - i);
            _Alignas(64) float tile[MR][NR];
            micro_kernel(kc, packed_a + i * kc, packed_b + j * kc, tile);
            /* At the edges, part of the tile comes from the zero filling. Leave it out. */
            for (size_t y = 0; y < height; y++)
                for (size_t x = 0; x < width; x++)
                    C[(i + y) * ldc + j + x] += tile[y][x];
        }
    }
}

static float *alloc_floats(size_t count)
{
    return aligned_alloc(64, round_up(count * sizeof(float), 64));
}

void matmul_blocked(size_t m, size_t n, size_t k,
                    const float *restrict A, size_t lda,
                    const float *restrict B, size_t ldb,
                    float *restrict C, size_t ldc)
{
    if (m == 0 || n == 0 || k == 0)
        return;

    /* No larger than this matrix needs. */
    const size_t max_kc = min_size(k, MATMUL_KC);
    float *packed_a = alloc_floats(round_up(min_size(m, MATMUL_MC), MR) * max_kc);
    float *packed_b = alloc_floats(round_up(min_size(n, MATMUL_NC), NR) * max_kc);
    if (!packed_a || !packed_b) {
        /* There is no way to report an error, so use the version that needs no memory. */
        free(packed_a);
        free(packed_b);
        matmul_reorder(m, n, k, A, lda, B, ldb, C, ldc);
        return;
    }

    for (size_t jc = 0; jc < n; jc += MATMUL_NC) {
        const size_t nc = min_size(MATMUL_NC, n - jc);
        for (size_t pc = 0; pc < k; pc += MATMUL_KC) {
            const size_t kc = min_size(MATMUL_KC, k - pc);
            pack_b(kc, nc, B + pc * ldb + jc, ldb, packed_b);
            for (size_t ic = 0; ic < m; ic += MATMUL_MC) {
                const size_t mc = min_size(MATMUL_MC, m - ic);
                pack_a(mc, kc, A + ic * lda + pc, lda, packed_a);
                multiply_block(mc, nc, kc, packed_a, packed_b, C + ic * ldc + jc, ldc);
            }
        }
    }

    free(packed_a);
    free(packed_b);
}
