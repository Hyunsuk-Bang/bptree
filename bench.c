/*
 * Times the on-disk tree next to the in-memory one, and counts how often the
 * disk version reads and writes the file. Usage: ./bench [number of keys]
 *
 * Nothing calls fsync, and the OS caches the file in memory, so this measures
 * the cost of the system calls and copying, not of the physical disk.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static uint64_t reads, writes;

static ssize_t counted_pread(int fd, void *buf, size_t n, off_t off)
{
    reads++;
    return pread(fd, buf, n, off);
}

static ssize_t counted_pwrite(int fd, const void *buf, size_t n, off_t off)
{
    writes++;
    return pwrite(fd, buf, n, off);
}

/* Included, not linked, so that its reads and writes go through the above. */
#define pread  counted_pread
#define pwrite counted_pwrite
#include "pager.c"
#undef pread
#undef pwrite

#include "bptree.h"
#include "dbtree.h"

#define PATH      "bench.db"
#define SCAN_KEYS 100

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint64_t rng(void)
{
    static uint64_t x = 88172645463325252u;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

static void shuffle(int64_t *a, int64_t n)
{
    for (int64_t i = n - 1; i > 0; i--) {
        int64_t j = (int64_t)(rng() % (uint64_t)(i + 1));
        int64_t tmp = a[i];
        a[i] = a[j];
        a[j] = tmp;
    }
}

static bool count_cb(int64_t key, int64_t value, void *ctx)
{
    CHECK(value == key * 2);
    ++*(int64_t *)ctx;
    return true;
}

/* Runs the same loop on both trees; i counts from 0 to ops - 1. */
#define BENCH(name, ops, mem_body, disk_body)                              \
    do {                                                                   \
        double t0 = now();                                                 \
        for (int64_t i = 0; i < (ops); i++) { mem_body; }                  \
        double t1 = now();                                                 \
        reads = writes = 0;                                                \
        for (int64_t i = 0; i < (ops); i++) { disk_body; }                 \
        double t2 = now();                                                 \
        printf("%-20s %10.2f %10.2f %10.2f %10.2f\n", name,                \
               (t1 - t0) * 1e6 / (double)(ops),                            \
               (t2 - t1) * 1e6 / (double)(ops),                            \
               (double)reads / (double)(ops),                              \
               (double)writes / (double)(ops));                            \
    } while (0)

int main(int argc, char **argv)
{
    int64_t n = argc > 1 ? strtoll(argv[1], NULL, 10) : 500000;
    if (n < SCAN_KEYS) {
        fprintf(stderr, "need at least %d keys\n", SCAN_KEYS);
        return 1;
    }
    int64_t *keys = malloc((size_t)n * sizeof(*keys));
    CHECK(keys != NULL);
    for (int64_t i = 0; i < n; i++)
        keys[i] = i;

    remove(PATH);
    BPTree *m = bpt_new();
    DBTree *d = dbt_open(PATH);
    CHECK(d != NULL);
    int64_t v, seen_m = 0, seen_d = 0, scans = n / SCAN_KEYS;

    printf("%lld keys, %d keys per node\n\n", (long long)n, BPT_MAX_KEYS);
    printf("%-20s %10s %10s %10s %10s\n", "", "memory", "disk", "reads",
           "writes");
    printf("%-20s %10s %10s %10s %10s\n", "", "us/op", "us/op", "per op",
           "per op");

    shuffle(keys, n);
    BENCH("random insert", n, bpt_insert(m, keys[i], keys[i] * 2),
          dbt_insert(d, keys[i], keys[i] * 2));
    CHECK(bpt_check(m) == (size_t)n && dbt_check(d) == (size_t)n);
    struct stat st;
    CHECK(stat(PATH, &st) == 0);

    shuffle(keys, n);
    BENCH("random get", n,
          CHECK(bpt_get(m, keys[i], &v) && v == keys[i] * 2),
          CHECK(dbt_get(d, keys[i], &v) && v == keys[i] * 2));
    BENCH("scan of 100 keys", scans,
          bpt_scan(m, i * SCAN_KEYS, (i + 1) * SCAN_KEYS - 1, count_cb, &seen_m),
          dbt_scan(d, i * SCAN_KEYS, (i + 1) * SCAN_KEYS - 1, count_cb, &seen_d));
    CHECK(seen_m == scans * SCAN_KEYS && seen_d == seen_m);

    shuffle(keys, n);
    BENCH("random delete", n, CHECK(bpt_delete(m, keys[i])),
          CHECK(dbt_delete(d, keys[i])));
    CHECK(bpt_check(m) == 0 && dbt_check(d) == 0);

    printf("\nfile size after the inserts: %.1f MB\n", (double)st.st_size / 1e6);
    bpt_free(m);
    dbt_close(d);
    free(keys);
    remove(PATH);
    return 0;
}
