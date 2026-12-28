/* Stages run in order, so the first failure is the next thing to work on. */
#include "dbtree.h"

#include <stdio.h>
#include <stdlib.h>

#define PATH "test_dbtree.db"
#define KEYS 500 /* random tests use keys 0..KEYS-1 */
#define OPS  4000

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

static bool stop_after_3(int64_t key, int64_t value, void *arg)
{
    (void)key, (void)value;
    return ++*(int *)arg < 3;
}

static void compare(const DBTree *t, const Model *m)
{
    for (int64_t k = 0; k < KEYS; k++) {
        int64_t v = 0;
        EXPECT(dbt_get(t, k, &v) == m->present[k]);
        EXPECT(!m->present[k] || v == m->value[k]);
    }
    for (int i = 0; i < 10; i++) {
        int64_t lo = rand() % KEYS, hi = lo + rand() % (KEYS - lo);
        ScanCtx c = {m, lo};
        dbt_scan(t, lo, hi, scan_cb, &c);
        for (; c.pos <= hi; c.pos++) /* the scan must not stop early */
            EXPECT(!m->present[c.pos]);
    }
}

static DBTree *reopen(DBTree *t)
{
    dbt_close(t);
    t = dbt_open(PATH);
    EXPECT(t != NULL);
    return t;
}

static void test_open(void)
{
    DBTree *t = dbt_open(PATH);
    EXPECT(t != NULL);
    EXPECT(dbt_check(t) == 0);
    t = reopen(t);
    EXPECT(dbt_check(t) == 0); /* reopening must not add a second root */
    dbt_close(t);
    dbt_close(NULL);
    EXPECT(dbt_open("no/such/directory/x.db") == NULL);
}

static void test_single_leaf(void)
{
    DBTree *t = dbt_open(PATH);
    int64_t v;
    EXPECT(!dbt_get(t, 1, &v));
    dbt_insert(t, 3, 30);
    dbt_insert(t, 1, 10);
    dbt_insert(t, 2, 20);
    dbt_insert(t, 2, 21);
    for (int i = 0; i < 2; i++) { /* before and after reopening */
        EXPECT(dbt_check(t) == 3);
        EXPECT(dbt_get(t, 1, &v) && v == 10);
        EXPECT(dbt_get(t, 2, &v) && v == 21);
        EXPECT(dbt_get(t, 3, NULL));
        EXPECT(!dbt_get(t, 4, &v));
        t = reopen(t);
    }
    dbt_close(t);
}

static void test_leaf_split(void)
{
    DBTree *t = dbt_open(PATH);
    for (int64_t k = 0; k <= BPT_MAX_KEYS; k++)
        dbt_insert(t, k, k * 10);
    if (BPT_MAX_KEYS <= 8)
        dbt_print(t);
    for (int i = 0; i < 2; i++) {
        EXPECT(dbt_check(t) == BPT_MAX_KEYS + 1);
        for (int64_t k = 0; k <= BPT_MAX_KEYS; k++) {
            int64_t v;
            EXPECT(dbt_get(t, k, &v) && v == k * 10);
        }
        t = reopen(t);
    }
    dbt_close(t);
}

static void test_sequential(void)
{
    for (int desc = 0; desc <= 1; desc++) {
        remove(PATH);
        DBTree *t = dbt_open(PATH);
        Model m = {0};
        for (int64_t i = 0; i < KEYS; i++) {
            int64_t k = desc ? KEYS - 1 - i : i;
            dbt_insert(t, k, i);
            m.present[k] = true;
            m.value[k] = i;
            EXPECT(dbt_check(t) == ++m.count);
        }
        compare(t, &m);
        int calls = 0;
        dbt_scan(t, 0, KEYS, stop_after_3, &calls);
        EXPECT(calls == 3);
        t = reopen(t);
        compare(t, &m);
        dbt_close(t);
    }
}

static void test_random(void)
{
    DBTree *t = dbt_open(PATH);
    Model m = {0};
    for (int i = 0; i < OPS; i++) {
        int64_t k = rand() % KEYS;
        dbt_insert(t, k, i);
        m.count += !m.present[k];
        m.present[k] = true;
        m.value[k] = i;
        EXPECT(dbt_check(t) == m.count);
        if (i % 100 == 0) {
            if (rand() % 2)
                t = reopen(t);
            compare(t, &m);
        }
    }
    t = reopen(t);
    compare(t, &m);
    dbt_close(t);
}

static long file_size(void)
{
    FILE *f = fopen(PATH, "rb");
    EXPECT(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    return size;
}

static void test_leaf_delete(void)
{
    DBTree *t = dbt_open(PATH);
    int64_t v;
    EXPECT(!dbt_delete(t, 1));
    for (int64_t k = 1; k <= 3; k++)
        dbt_insert(t, k, k * 10);
    EXPECT(!dbt_delete(t, 4));
    EXPECT(dbt_delete(t, 2));
    EXPECT(!dbt_delete(t, 2));
    t = reopen(t);
    EXPECT(dbt_check(t) == 2);
    EXPECT(dbt_get(t, 1, &v) && v == 10);
    EXPECT(!dbt_get(t, 2, &v));
    EXPECT(dbt_get(t, 3, &v) && v == 30);
    EXPECT(dbt_delete(t, 1));
    EXPECT(dbt_delete(t, 3));
    EXPECT(dbt_check(t) == 0);
    dbt_close(t);
}

/* Ascending deletes fix from the right sibling, descending from the left. */
static void test_delete_all(void)
{
    for (int desc = 0; desc <= 1; desc++) {
        remove(PATH);
        DBTree *t = dbt_open(PATH);
        Model m = {0};
        for (int64_t k = 0; k < KEYS; k++) {
            dbt_insert(t, k, k * 10);
            m.present[k] = true;
            m.value[k] = k * 10;
            m.count++;
        }
        for (int64_t i = 0; i < KEYS; i++) {
            int64_t k = desc ? KEYS - 1 - i : i;
            EXPECT(dbt_delete(t, k));
            EXPECT(!dbt_delete(t, k));
            m.present[k] = false;
            EXPECT(dbt_check(t) == --m.count);
            if (i % 50 == 0) {
                t = reopen(t);
                compare(t, &m);
            }
        }
        dbt_close(t);
    }
}

static void test_page_reuse(void)
{
    long size = 0;
    for (int round = 0; round < 5; round++) {
        DBTree *t = dbt_open(PATH);
        for (int64_t k = 0; k < KEYS; k++)
            dbt_insert(t, k, k);
        for (int64_t k = 0; k < KEYS; k++)
            EXPECT(dbt_delete(t, k));
        EXPECT(dbt_check(t) == 0);
        dbt_close(t);
        if (round == 0)
            size = file_size();
        EXPECT(file_size() == size); /* later rounds must not grow it */
    }
}

static void test_random_delete(void)
{
    DBTree *t = dbt_open(PATH);
    Model m = {0};
    for (int i = 0; i < OPS; i++) {
        int64_t k = rand() % KEYS;
        /* mostly inserts for a while, then mostly deletes, and so on */
        if (rand() % 10 < (i / 1000 % 2 ? 2 : 8)) {
            dbt_insert(t, k, i);
            m.count += !m.present[k];
            m.present[k] = true;
            m.value[k] = i;
        } else {
            EXPECT(dbt_delete(t, k) == m.present[k]);
            m.count -= m.present[k];
            m.present[k] = false;
        }
        EXPECT(dbt_check(t) == m.count);
        if (i % 100 == 0) {
            if (rand() % 2)
                t = reopen(t);
            compare(t, &m);
        }
    }
    t = reopen(t);
    compare(t, &m);
    dbt_close(t);
}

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
        {"open", test_open},
        {"single leaf", test_single_leaf},
        {"leaf split", test_leaf_split},
        {"sequential insert", test_sequential},
        {"random insert", test_random},
        {"delete from a leaf", test_leaf_delete},
        {"delete everything", test_delete_all},
        {"page reuse", test_page_reuse},
        {"random insert and delete", test_random_delete},
    };
    for (size_t i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        printf("%zu. %s\n", i + 1, tests[i].name);
        remove(PATH);
        tests[i].fn();
        printf("   ok\n");
    }
    remove(PATH);
    return 0;
}
