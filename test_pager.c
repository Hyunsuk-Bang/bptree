/* Stages run in order, so the first failure is the next thing to work on. */
#include "pager.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATH  "test_pager.db"
#define PAGES 200
#define OPS   5000

#define EXPECT(cond)                                                       \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__,     \
                    #cond);                                                \
            exit(1);                                                       \
        }                                                                  \
    } while (0)

static unsigned char model[PAGES + 1][PAGE_SIZE];

static void fill(unsigned char *buf)
{
    for (int i = 0; i < PAGE_SIZE; i++)
        buf[i] = (unsigned char)rand();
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

static void test_new_file(void)
{
    Pager *p = pager_open(PATH);
    EXPECT(p != NULL);
    EXPECT(pager_npages(p) == 1);
    EXPECT(pager_root(p) == NO_PAGE);
    pager_close(p);
    EXPECT(file_size() == PAGE_SIZE);
    EXPECT(pager_open("no/such/directory/x.db") == NULL);
}

static void test_read_write(void)
{
    unsigned char a[PAGE_SIZE], b[PAGE_SIZE], got[PAGE_SIZE];
    static const unsigned char zero[PAGE_SIZE];
    Pager *p = pager_open(PATH);
    PageId x = pager_alloc(p), y = pager_alloc(p);
    EXPECT(x == 1 && y == 2);
    pager_read(p, y, got);
    EXPECT(memcmp(got, zero, PAGE_SIZE) == 0);
    fill(a);
    fill(b);
    pager_write(p, x, a);
    pager_write(p, y, b);
    pager_read(p, x, got);
    EXPECT(memcmp(got, a, PAGE_SIZE) == 0);
    pager_read(p, y, got);
    EXPECT(memcmp(got, b, PAGE_SIZE) == 0);
    pager_close(p);
    EXPECT(file_size() == 3L * PAGE_SIZE);
}

static void test_reopen(void)
{
    unsigned char a[PAGE_SIZE], got[PAGE_SIZE];
    Pager *p = pager_open(PATH);
    pager_alloc(p);
    PageId id = pager_alloc(p);
    fill(a);
    pager_write(p, id, a);
    pager_set_root(p, id);
    pager_close(p);

    p = pager_open(PATH);
    EXPECT(p != NULL);
    EXPECT(pager_npages(p) == 3);
    EXPECT(pager_root(p) == id);
    pager_read(p, id, got);
    EXPECT(memcmp(got, a, PAGE_SIZE) == 0);
    EXPECT(pager_alloc(p) == 3);
    pager_close(p);
}

static void test_not_ours(void)
{
    static const int sizes[] = {10, PAGE_SIZE, 3 * PAGE_SIZE};
    for (int i = 0; i < 3; i++) {
        FILE *f = fopen(PATH, "wb");
        EXPECT(f != NULL);
        for (int j = 0; j < sizes[i]; j++)
            fputc('x', f);
        fclose(f);
        EXPECT(pager_open(PATH) == NULL);
        EXPECT(file_size() == sizes[i]); /* left untouched */
    }
}

static void test_random(void)
{
    unsigned char got[PAGE_SIZE];
    uint32_t n = 1;
    PageId root = NO_PAGE;
    Pager *p = pager_open(PATH);
    for (int i = 0; i < OPS; i++) {
        int op = rand() % 100;
        PageId id = n > 1 ? 1 + (PageId)rand() % (n - 1) : NO_PAGE;
        if (n == 1 || (op < 10 && n <= PAGES)) {
            EXPECT(pager_alloc(p) == n);
            memset(model[n++], 0, PAGE_SIZE);
        } else if (op < 50) {
            fill(model[id]);
            pager_write(p, id, model[id]);
        } else if (op < 95) {
            pager_read(p, id, got);
            EXPECT(memcmp(got, model[id], PAGE_SIZE) == 0);
        } else if (op < 98) {
            pager_set_root(p, root = id);
        } else {
            pager_close(p);
            p = pager_open(PATH);
            EXPECT(p != NULL);
        }
        EXPECT(pager_npages(p) == n);
        EXPECT(pager_root(p) == root);
    }
    pager_close(p);
}

static void test_free(void)
{
    unsigned char a[PAGE_SIZE], got[PAGE_SIZE];
    Pager *p = pager_open(PATH);
    PageId x = pager_alloc(p), y = pager_alloc(p), z = pager_alloc(p);
    fill(a);
    pager_write(p, y, a);
    EXPECT(pager_nfree(p) == 0);
    pager_free(p, x);
    EXPECT(pager_nfree(p) == 1);
    pager_free(p, z);
    EXPECT(pager_nfree(p) == 2);
    EXPECT(pager_npages(p) == 4); /* the file keeps its size */
    pager_read(p, y, got);
    EXPECT(memcmp(got, a, PAGE_SIZE) == 0);
    pager_close(p);
}

static void test_reuse(void)
{
    unsigned char a[PAGE_SIZE], got[PAGE_SIZE];
    static const unsigned char zero[PAGE_SIZE];
    Pager *p = pager_open(PATH);
    PageId ids[3];
    fill(a);
    for (int i = 0; i < 3; i++) {
        ids[i] = pager_alloc(p);
        pager_write(p, ids[i], a);
    }
    pager_free(p, ids[0]);
    pager_free(p, ids[2]);
    pager_close(p);

    p = pager_open(PATH); /* the list must survive reopening */
    EXPECT(pager_nfree(p) == 2);
    PageId x = pager_alloc(p), y = pager_alloc(p);
    EXPECT((x == ids[0] && y == ids[2]) || (x == ids[2] && y == ids[0]));
    EXPECT(pager_nfree(p) == 0);
    EXPECT(pager_npages(p) == 4);
    pager_read(p, x, got);
    EXPECT(memcmp(got, zero, PAGE_SIZE) == 0);
    pager_read(p, y, got);
    EXPECT(memcmp(got, zero, PAGE_SIZE) == 0);
    EXPECT(pager_alloc(p) == 4); /* list empty: the file grows again */
    pager_close(p);
}

static void test_random_free(void)
{
    static const unsigned char zero[PAGE_SIZE];
    unsigned char got[PAGE_SIZE];
    bool used[PAGES + 1] = {false};
    uint32_t n = 1, nfree = 0;
    Pager *p = pager_open(PATH);
    for (int i = 0; i < OPS; i++) {
        PageId id = 1 + (PageId)rand() % PAGES;
        if (used[id]) {
            pager_read(p, id, got);
            EXPECT(memcmp(got, model[id], PAGE_SIZE) == 0);
            pager_free(p, id);
            used[id] = false;
            nfree++;
        } else if (nfree > 0 || n <= PAGES) {
            id = pager_alloc(p);
            if (nfree > 0) {
                EXPECT(id < n && !used[id]);
                nfree--;
            } else {
                EXPECT(id == n);
                n++;
            }
            used[id] = true;
            pager_read(p, id, got);
            EXPECT(memcmp(got, zero, PAGE_SIZE) == 0);
            fill(model[id]);
            pager_write(p, id, model[id]);
        }
        if (rand() % 50 == 0) {
            pager_close(p);
            p = pager_open(PATH);
            EXPECT(p != NULL);
        }
        EXPECT(pager_npages(p) == n);
        EXPECT(pager_nfree(p) == nfree);
    }
    pager_close(p);
}

int main(int argc, char **argv)
{
    unsigned seed = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 1;
    srand(seed);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("seed %u\n", seed);

    static const struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"new file", test_new_file},
        {"read and write", test_read_write},
        {"reopen", test_reopen},
        {"reject other files", test_not_ours},
        {"random", test_random},
        {"free", test_free},
        {"reuse", test_reuse},
        {"random free", test_random_free},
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
