/*
 * Stage 3: a hand-written AVX2/FMA micro-kernel.
 *
 * Blocking, packing and block sizes are the same as in stage 2, whose comments explain
 * them. Two things change:
 *   - the micro-kernel uses AVX2 instructions directly, instead of relying on the compiler;
 *   - full tiles are added straight into C, without a temporary copy.
 *
 * Without AVX2 and FMA, this version falls back to stage 2.
 */
#include "matmul.h"

/* The build can override these: the tests use tiny blocks to cross every boundary. */
#ifndef MATMUL_KC
#define MATMUL_KC 256
#endif
#ifndef MATMUL_MC
#define MATMUL_MC 144
#endif
#ifndef MATMUL_NC
#define MATMUL_NC 4080
#endif

#if defined(__AVX2__) && defined(__FMA__)

#include <immintrin.h>
#include <stdlib.h>
#include <string.h>

#define MR 6
#define NR 16

_Static_assert(MATMUL_MC % MR == 0, "MC must be a multiple of MR");
_Static_assert(MATMUL_NC % NR == 0, "NC must be a multiple of NR");

const bool matmul_avx2_is_fallback = false;

static size_t min_size(size_t a, size_t b)
{
    return a < b ? a : b;
}

static size_t round_up(size_t x, size_t multiple)
{
    return (x + multiple - 1) / multiple * multiple;
}

/* Strips NR columns wide, row by row. A narrow last strip is filled up with zeros. */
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

/* Strips MR rows tall, column by column. A short last strip is filled up with zeros. */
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

/* c[0..15] += the two halves of one row of the tile. C may be misaligned. */
static inline void add_row(float *c, __m256 left, __m256 right)
{
    _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), left));
    _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), right));
}

/*
 * 6 x 16 tile of C += strip of A (6 x kc) times strip of B (kc x 16).
 *
 * AVX2 has 16 registers of 8 floats, and this uses all of them: 12 for the running sums
 * (s<row><half>), 2 for a row of B, and 2 for values of A.
 */
static void micro_kernel(size_t kc, const float *restrict a, const float *restrict b,
                         float *restrict c, size_t ldc)
{
    __m256 s00 = _mm256_setzero_ps(), s01 = _mm256_setzero_ps();
    __m256 s10 = _mm256_setzero_ps(), s11 = _mm256_setzero_ps();
    __m256 s20 = _mm256_setzero_ps(), s21 = _mm256_setzero_ps();
    __m256 s30 = _mm256_setzero_ps(), s31 = _mm256_setzero_ps();
    __m256 s40 = _mm256_setzero_ps(), s41 = _mm256_setzero_ps();
    __m256 s50 = _mm256_setzero_ps(), s51 = _mm256_setzero_ps();

    for (size_t p = 0; p < kc; p++) {
        /* The packed strip of B is always aligned; only C may not be. */
        const __m256 b0 = _mm256_load_ps(b);
        const __m256 b1 = _mm256_load_ps(b + 8);

        /* Two rows at a time, so that two registers are enough for the values of A. */
        __m256 x = _mm256_broadcast_ss(a);
        __m256 y = _mm256_broadcast_ss(a + 1);
        s00 = _mm256_fmadd_ps(x, b0, s00);
        s01 = _mm256_fmadd_ps(x, b1, s01);
        s10 = _mm256_fmadd_ps(y, b0, s10);
        s11 = _mm256_fmadd_ps(y, b1, s11);

        x = _mm256_broadcast_ss(a + 2);
        y = _mm256_broadcast_ss(a + 3);
        s20 = _mm256_fmadd_ps(x, b0, s20);
        s21 = _mm256_fmadd_ps(x, b1, s21);
        s30 = _mm256_fmadd_ps(y, b0, s30);
        s31 = _mm256_fmadd_ps(y, b1, s31);

        x = _mm256_broadcast_ss(a + 4);
        y = _mm256_broadcast_ss(a + 5);
        s40 = _mm256_fmadd_ps(x, b0, s40);
        s41 = _mm256_fmadd_ps(x, b1, s41);
        s50 = _mm256_fmadd_ps(y, b0, s50);
        s51 = _mm256_fmadd_ps(y, b1, s51);

        /* Fetch the values of A needed about 10 steps from now. This gained 1.5-2% when
         * measured. A prefetch past the end of the buffer is harmless: it cannot fault. */
        _mm_prefetch((const char *)(a + 64), _MM_HINT_T0);
        a += MR;
        b += NR;
    }

    add_row(c, s00, s01);
    add_row(c + ldc, s10, s11);
    add_row(c + 2 * ldc, s20, s21);
    add_row(c + 3 * ldc, s30, s31);
    add_row(c + 4 * ldc, s40, s41);
    add_row(c + 5 * ldc, s50, s51);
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
            const float *a = packed_a + i * kc, *b = packed_b + j * kc;
            float *c = C + i * ldc + j;

            if (height == MR && width == NR) {
                micro_kernel(kc, a, b, c, ldc);
                continue;
            }
            /* The micro-kernel always writes a whole tile, which would run past the edge
             * of C. Use a temporary tile here, and add only the part that belongs to C. */
            _Alignas(64) float tile[MR * NR] = { 0.0f };
            micro_kernel(kc, a, b, tile, NR);
            for (size_t y = 0; y < height; y++)
                for (size_t x = 0; x < width; x++)
                    c[y * ldc + x] += tile[y * NR + x];
        }
    }
}

static float *alloc_floats(size_t count)
{
    return aligned_alloc(64, round_up(count * sizeof(float), 64));
}

void matmul_avx2(size_t m, size_t n, size_t k,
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

#else /* no AVX2 or no FMA */

const bool matmul_avx2_is_fallback = true;

void matmul_avx2(size_t m, size_t n, size_t k,
                 const float *restrict A, size_t lda,
                 const float *restrict B, size_t ldb,
                 float *restrict C, size_t ldc)
{
    matmul_blocked(m, n, k, A, lda, B, ldb, C, ldc);
}

#endif
