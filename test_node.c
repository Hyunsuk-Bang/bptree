/* Stages run in order, so the first failure is the next thing to work on. */
#include "node.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATH  "test_node.db"
#define NODES 300

#define EXPECT(cond)                                                       \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__,     \
                    #cond);                                                \
            exit(1);                                                       \
        }                                                                  \
    } while (0)

static Node random_node(void)
{
    Node n;
    memset(&n, 0, sizeof n);
    n.leaf = (uint32_t)rand() % 2;
    n.nkeys = (uint32_t)rand() % (BPT_MAX_KEYS + 1);
    for (uint32_t i = 0; i < n.nkeys; i++)
        n.keys[i] = ((int64_t)rand() << 32) - rand();
    if (n.leaf) {
        for (uint32_t i = 0; i < n.nkeys; i++)
            n.values[i] = ((int64_t)rand() << 32) - rand();
        n.next = (PageId)rand();
    } else {
        for (uint32_t i = 0; i <= n.nkeys; i++)
            n.children[i] = (PageId)rand();
    }
    return n;
}

static void expect_same(const Node *a, const Node *b)
{
    EXPECT(a->leaf == b->leaf);
    EXPECT(a->nkeys == b->nkeys);
    for (uint32_t i = 0; i < a->nkeys; i++)
        EXPECT(a->keys[i] == b->keys[i]);
    if (a->leaf) {
        for (uint32_t i = 0; i < a->nkeys; i++)
            EXPECT(a->values[i] == b->values[i]);
        EXPECT(a->next == b->next);
    } else {
        for (uint32_t i = 0; i <= a->nkeys; i++)
            EXPECT(a->children[i] == b->children[i]);
    }
}

static void test_save_load(void)
{
    Pager *p = pager_open(PATH);
    PageId id = pager_alloc(p);
    for (int i = 0; i < 200; i++) {
        Node n = random_node(), got;
        memset(&got, 0xAA, sizeof got);
        node_save(p, id, &n);
        node_load(p, id, &got);
        expect_same(&n, &got);
    }
    pager_close(p);
}

static void test_page_contents(void)
{
    unsigned char page[PAGE_SIZE];
    Pager *p = pager_open(PATH);
    PageId id = pager_alloc(p);
    memset(page, 0xAA, sizeof page);
    pager_write(p, id, page);
    Node n = random_node();
    node_save(p, id, &n);
    pager_read(p, id, page);
    for (size_t i = sizeof n; i < PAGE_SIZE; i++)
        EXPECT(page[i] == 0); /* the unused part of the page is zeroed */
    pager_close(p);
}

static void test_alloc(void)
{
    Pager *p = pager_open(PATH);
    for (int leaf = 0; leaf <= 1; leaf++) {
        Node n, got;
        memset(&n, 0xAA, sizeof n);
        PageId id = node_alloc(p, leaf, &n);
        EXPECT(id == (PageId)leaf + 1);
        EXPECT(pager_npages(p) == id + 1);
        EXPECT(n.leaf == (uint32_t)leaf);
        EXPECT(n.nkeys == 0);
        EXPECT(leaf ? n.next == NO_PAGE : n.children[0] == NO_PAGE);
        node_load(p, id, &got);
        expect_same(&n, &got);
    }
    pager_close(p);
}

static void test_reopen(void)
{
    static Node model[NODES];
    static PageId ids[NODES];
    Pager *p = pager_open(PATH);
    for (int i = 0; i < NODES; i++) {
        ids[i] = node_alloc(p, true, &model[i]);
        model[i] = random_node();
        node_save(p, ids[i], &model[i]);
    }
    pager_close(p);

    p = pager_open(PATH);
    EXPECT(p != NULL);
    for (int i = 0; i < NODES; i++) {
        Node got;
        node_load(p, ids[i], &got);
        expect_same(&model[i], &got);
    }
    pager_close(p);
}

int main(int argc, char **argv)
{
    unsigned seed = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 1;
    srand(seed);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("seed %u, max keys %d, node size %zu of %d bytes\n", seed,
           BPT_MAX_KEYS, sizeof(Node), PAGE_SIZE);

    static const struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"save and load", test_save_load},
        {"page contents", test_page_contents},
        {"alloc", test_alloc},
        {"reopen", test_reopen},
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
