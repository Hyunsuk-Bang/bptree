/* Stages run in order, so the first failure is the next thing to work on. */
#include "bptree.h"

#include <stdio.h>
#include <stdlib.h>

#define KEYS 500 /* random tests use keys 0..KEYS-1 */
#define OPS  50000

#define EXPECT(cond)                                                       \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__,     \
                    #cond);                                                \
            exit(1);                                                       \
        }                                                                  \
    } while (0)

/* The reference model: a plain array indexed by key. */
typedef struct {
    bool    present[KEYS];
    int64_t value[KEYS];
    size_t  count;
} Model;

typedef struct {
    const Model *m;
    int64_t      pos; /* next key to look for */
} ScanCtx;

static bool scan_cb(int64_t key, int64_t value, void *arg)
{
    ScanCtx *c = arg;
    while (c->pos < KEYS && !c->m->present[c->pos])
        c->pos++;
    EXPECT(c->pos == key);
    EXPECT(c->m->value[key] == value);
    c->pos++;
    return true;
}

static void compare(const BPTree *t, const Model *m)
{
    for (int64_t k = 0; k < KEYS; k++) {
        int64_t v = 0;
        EXPECT(bpt_get(t, k, &v) == m->present[k]);
        EXPECT(!m->present[k] || v == m->value[k]);
    }
    int64_t lo = rand() % KEYS, hi = lo + rand() % (KEYS - lo);
    ScanCtx c = {m, lo};
    bpt_scan(t, lo, hi, scan_cb, &c);
    for (; c.pos <= hi; c.pos++) /* the scan must not stop early */
        EXPECT(!m->present[c.pos]);
}

static void test_single_leaf(void)
{
    BPTree *t = bpt_new();
    int64_t v;
    EXPECT(!bpt_get(t, 1, &v));
    bpt_insert(t, 3, 30);
    bpt_insert(t, 1, 10);
    bpt_insert(t, 2, 20);
    bpt_insert(t, 2, 21);
    EXPECT(bpt_check(t) == 3);
    EXPECT(bpt_get(t, 1, &v) && v == 10);
    EXPECT(bpt_get(t, 2, &v) && v == 21);
    EXPECT(bpt_get(t, 3, &v) && v == 30);
    EXPECT(!bpt_get(t, 4, &v));
    bpt_free(t);
}

static void test_leaf_split(void)
{
    BPTree *t = bpt_new();
    for (int64_t k = 0; k <= BPT_MAX_KEYS; k++)
        bpt_insert(t, k, k * 10);
    EXPECT(bpt_check(t) == BPT_MAX_KEYS + 1);
    for (int64_t k = 0; k <= BPT_MAX_KEYS; k++) {
        int64_t v;
        EXPECT(bpt_get(t, k, &v) && v == k * 10);
    }
    bpt_print(t);
    bpt_free(t);
}

static void test_sequential(void)
{
    for (int desc = 0; desc <= 1; desc++) {
        BPTree *t = bpt_new();
        Model m = {0};
        for (int64_t i = 0; i < KEYS; i++) {
            int64_t k = desc ? KEYS - 1 - i : i;
            bpt_insert(t, k, i);
            m.present[k] = true;
            m.value[k] = i;
            EXPECT(bpt_check(t) == ++m.count);
        }
        compare(t, &m);
        bpt_free(t);
    }
}

static void random_ops(bool with_delete)
{
    BPTree *t = bpt_new();
    Model m = {0};
    for (int i = 0; i < OPS; i++) {
        int64_t k = rand() % KEYS;
        /* Alternate between mostly growing and mostly shrinking. */
        int delete_pct = (i / 5000) % 2 ? 80 : 20;
        if (with_delete && rand() % 100 < delete_pct) {
            EXPECT(bpt_delete(t, k) == m.present[k]);
            m.count -= m.present[k];
            m.present[k] = false;
        } else {
            bpt_insert(t, k, i);
            m.count += !m.present[k];
            m.present[k] = true;
            m.value[k] = i;
        }
        EXPECT(bpt_check(t) == m.count);
        if (i % 100 == 0)
            compare(t, &m);
    }
    compare(t, &m);
    if (with_delete) {
        for (int64_t k = 0; k < KEYS; k++) {
            EXPECT(bpt_delete(t, k) == m.present[k]);
            bpt_check(t);
        }
        EXPECT(bpt_check(t) == 0);
    }
    bpt_free(t);
}

static void test_random_insert(void) { random_ops(false); }
static void test_random_delete(void) { random_ops(true); }

int main(int argc, char **argv)
{
    unsigned seed = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 1;
    srand(seed);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("seed %u, max keys %d\n", seed, BPT_MAX_KEYS);

    static const struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"single leaf", test_single_leaf},
        {"leaf split", test_leaf_split},
        {"sequential insert", test_sequential},
        {"random insert", test_random_insert},
        {"random insert + delete", test_random_delete},
    };
    for (size_t i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        printf("%zu. %s\n", i + 1, tests[i].name);
        tests[i].fn();
        printf("   ok\n");
    }
    return 0;
}
