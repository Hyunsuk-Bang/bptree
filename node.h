#ifndef NODE_H
#define NODE_H

#include "bptree.h"
#include "pager.h"

/*
 * A node as stored in a page. It holds page ids instead of pointers, so its
 * bytes mean the same thing after the program restarts.
 */
typedef struct {
    uint32_t leaf;
    uint32_t nkeys;
    int64_t  keys[BPT_MAX_KEYS + 1];
    union {
        PageId children[BPT_MAX_KEYS + 2]; /* internal: nkeys + 1 used */
        struct {
            int64_t values[BPT_MAX_KEYS + 1];
            PageId  next;                  /* NO_PAGE in the last leaf */
        };                                 /* leaf */
    };
} Node;

_Static_assert(sizeof(Node) <= PAGE_SIZE, "BPT_MAX_KEYS is too big for a page");

/* A loaded Node is a COPY: changes reach the file only through node_save. */
void node_load(Pager *p, PageId id, Node *n);
void node_save(Pager *p, PageId id, const Node *n);

/* Allocates a page for an empty node, sets *n to that node, returns its id. */
PageId node_alloc(Pager *p, bool leaf, Node *n);

#endif
