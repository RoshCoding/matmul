/*
 * Benchmark for every registered version on square matrices.
 *
 * Prints a table and writes a CSV holding the timings and the conditions they were
 * measured under. Usernames, paths and the computer's name are never recorded.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "matmul.h"

#ifndef BUILD_FLAGS
#define BUILD_FLAGS "unknown"
#endif

#define SAMPLES 11
#define MIN_SAMPLE_SECONDS 0.05
#define MAX_ROWS 256

/* Powers of two and their odd neighbours: a gap between the two points at cache
 * conflicts caused by power-of-two strides. */
static const size_t DEFAULT_SIZES[] = {
    64, 127, 128, 255, 256, 511, 512, 1023, 1024, 2047, 2048,
};
#define NSIZES (sizeof DEFAULT_SIZES / sizeof DEFAULT_SIZES[0])

struct row {
    const struct matmul_version *version;
    size_t n;
    size_t calls;
    double best, median, worst;   /* seconds per call */
};

static void die(const char *message)
{
    fprintf(stderr, "bench: %s\n", message);
    exit(1);
}

/* First line of a file, or "unknown". */
static void read_line(const char *path, char *out, size_t size)
{
    snprintf(out, size, "unknown");
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    if (fgets(out, (int)size, f))
        out[strcspn(out, "\n")] = '\0';
    fclose(f);
}

/* True if a kernel CPU list such as "0-3,6" contains cpu. */
static bool cpu_in_list(const char *list, int cpu)
{
    while (*list) {
        char *end;
        long lo = strtol(list, &end, 10);
        if (end == list)
            return false;
        long hi = lo;
        if (*end == '-')
            hi = strtol(end + 1, &end, 10);
        if (cpu >= lo && cpu <= hi)
            return true;
        list = *end == ',' ? end + 1 : end;
        if (*end != ',')
            break;
    }
    return false;
}

static void pin_to_p_core(int cpu)
{
    char list[256];
    read_line("/sys/devices/cpu_core/cpus", list, sizeof list);
    /* The file only exists on hybrid CPUs. Elsewhere all cores are alike. */
    if (strcmp(list, "unknown") != 0 && !cpu_in_list(list, cpu))
        die("the chosen --core is not a P-core");

    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET((size_t)cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0)
        die("could not pin to the chosen core");
}

/* On AC if a mains adapter is online, or if there is no mains adapter to ask. */
static bool on_ac_power(void)
{
    DIR *dir = opendir("/sys/class/power_supply");
    if (!dir)
        return true;
    bool found_mains = false, online = false;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.')
            continue;
        char path[512], value[64];
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", entry->d_name);
        read_line(path, value, sizeof value);
        if (strcmp(value, "Mains") != 0)
            continue;
        found_mains = true;
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/online", entry->d_name);
        read_line(path, value, sizeof value);
        online |= strcmp(value, "1") == 0;
    }
    closedir(dir);
    return online || !found_mains;
}

static void read_cpu_model(char *out, size_t size)
{
    snprintf(out, size, "unknown");
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f)
        return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "model name", 10) == 0) {
            char *colon = strchr(line, ':');
            if (colon && colon[1] == ' ') {
                colon[strcspn(colon, "\n")] = '\0';
                snprintf(out, size, "%s", colon + 2);
            }
            break;
        }
    }
    fclose(f);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* 64-byte aligned, and written here so page faults happen before the timing. */
static float *make_matrix(size_t count, uint32_t seed)
{
    size_t bytes = (count * sizeof(float) + 63) / 64 * 64;
    float *x = aligned_alloc(64, bytes);
    if (!x)
        die("out of memory");
    uint32_t state = seed;
    for (size_t i = 0; i < count; i++) {
        state = state * 1664525u + 1013904223u;
        x[i] = (float)(state >> 8) / 8388608.0f - 1.0f;   /* [-1, 1) */
    }
    return x;
}

static double time_calls(matmul_fn fn, size_t n, size_t calls,
                         const float *A, const float *B, float *C)
{
    memset(C, 0, n * n * sizeof *C);
    double start = now();
    for (size_t i = 0; i < calls; i++)
        fn(n, n, n, A, n, B, n, C, n);
    return now() - start;
}

static int compare_doubles(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/*
 * Every sample gets fresh matrices. Speed depends on which physical memory pages they
 * land in (by up to 10% for naive at n = 256), so a single allocation would give a
 * steady but unrepresentative number. Old matrices are kept until the end, because
 * freed pages would otherwise be handed straight back.
 */
static struct row measure(const struct matmul_version *v, size_t n)
{
    float *A[SAMPLES], *B[SAMPLES], *C[SAMPLES];
    for (int s = 0; s < SAMPLES; s++) {
        A[s] = make_matrix(n * n, 1);
        B[s] = make_matrix(n * n, 2);
        C[s] = make_matrix(n * n, 3);
    }

    /* Find how many calls fill one sample. This is also the warm-up. */
    size_t calls = 1;
    double elapsed = time_calls(v->fn, n, 1, A[0], B[0], C[0]);
    while (elapsed < MIN_SAMPLE_SECONDS) {
        double scale = elapsed > 0 ? MIN_SAMPLE_SECONDS / elapsed * 1.2 : 10;
        if (scale > 10)
            scale = 10;
        calls = (size_t)((double)calls * scale) + 1;
        elapsed = time_calls(v->fn, n, calls, A[0], B[0], C[0]);
    }

    double t[SAMPLES];
    for (int s = 0; s < SAMPLES; s++)
        t[s] = time_calls(v->fn, n, calls, A[s], B[s], C[s]) / (double)calls;
    qsort(t, SAMPLES, sizeof t[0], compare_doubles);

    for (int s = 0; s < SAMPLES; s++) {
        free(A[s]);
        free(B[s]);
        free(C[s]);
    }
    return (struct row){ v, n, calls, t[0], t[SAMPLES / 2], t[SAMPLES - 1] };
}

static double gflops(size_t n, double seconds)
{
    return 2.0 * (double)n * (double)n * (double)n / seconds / 1e9;
}

static double spread_percent(const struct row *r)
{
    return (r->worst - r->best) / r->median * 100.0;
}

/* Whole number of at least `min`, or exit. */
static long parse_number(const char *option, const char *text, long min)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (end == text || *end || errno || value < min || value > 1000000) {
        fprintf(stderr, "bench: %s needs a whole number from %ld up, got \"%s\"\n",
                option, min, text);
        exit(1);
    }
    return value;
}

static bool version_exists(const char *name)
{
    for (size_t i = 0; i < matmul_version_count; i++)
        if (strcmp(matmul_versions[i].name, name) == 0)
            return true;
    return false;
}

/*
 * Versions that pack allocate buffers on every call. By default, glibc may return freed
 * memory to the system and then pay for page faults to get it back, and whether it does
 * depends on what ran earlier in the process. That cost up to a fifth of the speed around
 * n = 256. Keeping freed memory makes results independent of the order of the runs.
 *
 * Returns false where this is not possible: other C libraries, and sanitizer builds.
 */
static bool keep_freed_memory(void)
{
#ifdef __GLIBC__
    return mallopt(M_MMAP_THRESHOLD, 32 * 1024 * 1024) && mallopt(M_TRIM_THRESHOLD, INT_MAX);
#else
    return false;
#endif
}

static void usage(void)
{
    puts("usage: bench [--version NAME] [--size N] [--core CPU] [--out-dir DIR] [--allow-battery]");
}

int main(int argc, char **argv)
{
    const char *only_version = NULL, *out_dir = "results";
    size_t only_size = 0;
    int core = 1;
    bool allow_battery = false;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(arg, "--allow-battery") == 0) {
            allow_battery = true;
            continue;
        }
        if (strcmp(arg, "--help") == 0) {
            usage();
            return 0;
        }
        if (!value) {
            usage();
            return 1;
        }
        if (strcmp(arg, "--version") == 0)
            only_version = value;
        else if (strcmp(arg, "--size") == 0)
            only_size = (size_t)parse_number(arg, value, 1);
        else if (strcmp(arg, "--core") == 0)
            core = (int)parse_number(arg, value, 0);
        else if (strcmp(arg, "--out-dir") == 0)
            out_dir = value;
        else {
            usage();
            return 1;
        }
        i++;
    }
    if (only_version && !version_exists(only_version))
        die("no version with that name");
    if (access(out_dir, W_OK) != 0)   /* checked now, not after a long run */
        die("cannot write to the output folder; does it exist?");

    bool ac_at_start = on_ac_power();
    if (!ac_at_start && !allow_battery)
        die("on battery, so results would not be comparable.\n"
            "       Plug in, or pass --allow-battery for a run that cannot be reported.");

    pin_to_p_core(core);
    const bool keeps_memory = keep_freed_memory();
    if (!keeps_memory)
        puts("note: cannot control the memory allocator, so results may depend on the run order");

    const char *commit = getenv("MATMUL_COMMIT");
    const char *dirty = getenv("MATMUL_DIRTY");
    if (!commit || !*commit)
        commit = "none";
    if (!dirty || !*dirty)
        dirty = "unknown";

    static struct row rows[MAX_ROWS];
    size_t count = 0;
    bool used_fallback = false;

    printf("%-12s %6s %8s %14s %14s %8s\n",
           "version", "n", "threads", "median GFLOP/s", "best GFLOP/s", "spread");
    for (size_t v = 0; v < matmul_version_count; v++) {
        const struct matmul_version *version = &matmul_versions[v];
        if (only_version && strcmp(only_version, version->name) != 0)
            continue;
        if (version->is_fallback && *version->is_fallback) {
            used_fallback = true;
            printf("note: this build cannot run %s, so its rows measure an earlier stage\n",
                   version->name);
        }
        for (size_t s = 0; s < (only_size ? 1 : NSIZES); s++) {
            size_t n = only_size ? only_size : DEFAULT_SIZES[s];
            if (version->max_n && n > version->max_n)
                continue;
            if (count == MAX_ROWS)
                die("too many rows");
            struct row r = measure(version, n);
            rows[count++] = r;
            printf("%-12s %6zu %8d %14.3f %14.3f %7.1f%%\n", version->name, n, 1,
                   gflops(n, r.median), gflops(n, r.best), spread_percent(&r));
            fflush(stdout);
        }
    }
    if (count == 0)
        die("nothing to run: the size is above the cap of every chosen version");

    /* Checked again because the charger may have been pulled during the run. */
    bool ac = ac_at_start && on_ac_power();
    bool reportable = ac && !allow_battery && !used_fallback && keeps_memory
                      && strcmp(dirty, "no") == 0 && strcmp(commit, "none") != 0;

    char cpu[256], governor[64], preference[64], huge_pages[128], path[512];
    read_cpu_model(cpu, sizeof cpu);
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", core);
    read_line(path, governor, sizeof governor);
    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/cpufreq/energy_performance_preference", core);
    read_line(path, preference, sizeof preference);
    read_line("/sys/kernel/mm/transparent_hugepage/enabled", huge_pages, sizeof huge_pages);

    char stamp[32];
    time_t t = time(NULL);
    strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", localtime(&t));
    snprintf(path, sizeof path, "%s/%s-%s.csv", out_dir, stamp, commit);

    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "bench: cannot write %s: %s\n", path, strerror(errno));
        return 1;
    }
    fprintf(f, "# cpu: %s\n# core: %d\n# governor: %s\n# power_preference: %s\n"
               "# on_ac: %s\n# huge_pages: %s\n# compiler: gcc %s\n# flags: %s\n"
               "# commit: %s\n# dirty: %s\n# used_fallback: %s\n# keeps_freed_memory: %s\n"
               "# reportable: %s\n",
            cpu, core, governor, preference, ac ? "yes" : "no", huge_pages, __VERSION__,
            BUILD_FLAGS, commit, dirty, used_fallback ? "yes" : "no",
            keeps_memory ? "yes" : "no", reportable ? "yes" : "no");
    fprintf(f, "version,stage,m,n,k,threads,samples,calls_per_sample,best_s,median_s,worst_s,"
               "gflops_median,gflops_best,spread_pct,reportable\n");
    for (size_t i = 0; i < count; i++) {
        const struct row *r = &rows[i];
        fprintf(f, "%s,%d,%zu,%zu,%zu,%d,%d,%zu,%.9g,%.9g,%.9g,%.4f,%.4f,%.2f,%s\n",
                r->version->name, r->version->stage, r->n, r->n, r->n, 1, SAMPLES, r->calls,
                r->best, r->median, r->worst, gflops(r->n, r->median), gflops(r->n, r->best),
                spread_percent(r), reportable ? "yes" : "no");
    }
    if (fclose(f) != 0)
        die("writing the CSV failed");

    printf("\nreportable: %s\nwrote %s\n", reportable ? "yes" : "no", path);
    return 0;
}
