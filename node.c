#include "node.h"
#include "bptree.h"
#include "pager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__,         \
                    __LINE__, #cond);                                      \
            abort();                                                       \
        }                                                                  \
    } while (0)

void node_save(Pager *p, PageId id, const Node *n)
{
    CHECK(p != NULL);
    CHECK(id != NO_PAGE);
    CHECK(n->nkeys <= BPT_MAX_KEYS);

    char buf[PAGE_SIZE] = {0};
    memcpy(buf, n, sizeof(*n));
    pager_write(p, id, buf);
}

void node_load(Pager *p, PageId id, Node *n)
{
    CHECK(p != NULL);
    CHECK(id != NO_PAGE);
    CHECK(n != NULL);

    char buf[PAGE_SIZE] = {0};
    pager_read(p, id, buf);
    memcpy(n, buf, sizeof(*n));

    CHECK(n->nkeys <= BPT_MAX_KEYS);
}

PageId node_alloc(Pager *p, bool leaf, Node *n)
{
    memset(n, 0, sizeof(*n));
    n->leaf = leaf;
    PageId id = pager_alloc(p);
    node_save(p, id, n);
    return id;
}
