#include "matmul.h"

/*
 * The one list of all versions. Tests and benchmarks loop over it, so a version
 * stays built, tested and measured for as long as it is here. Never remove a line.
 */
const struct matmul_version matmul_versions[] = {
    { .name = "naive", .stage = 0, .fn = matmul_naive, .max_n = 1024, .threaded = false },
    { .name = "reorder", .stage = 1, .fn = matmul_reorder, .max_n = 0, .threaded = false },
    { .name = "blocked", .stage = 2, .fn = matmul_blocked, .max_n = 0, .threaded = false },
    { .name = "avx2", .stage = 3, .fn = matmul_avx2, .max_n = 0, .threaded = false,
      .is_fallback = &matmul_avx2_is_fallback },
};

const size_t matmul_version_count = sizeof matmul_versions / sizeof matmul_versions[0];
