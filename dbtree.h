#ifndef DBTREE_H
#define DBTREE_H

#include "bptree.h" /* BPT_MAX_KEYS, bpt_scan_fn */

/* The B+ tree from bptree.h, stored in a file. */
typedef struct DBTree DBTree;

/* Opens or creates a tree. NULL if the file can't be used. */
DBTree *dbt_open(const char *path);
void    dbt_close(DBTree *t);

bool dbt_get(const DBTree *t, int64_t key, int64_t *value);
void dbt_insert(DBTree *t, int64_t key, int64_t value); /* overwrites */
bool dbt_delete(DBTree *t, int64_t key); /* false if key is absent */
void dbt_scan(const DBTree *t, int64_t lo, int64_t hi,  /* lo <= key <= hi */
              bpt_scan_fn fn, void *ctx);

/* Debugging: check() aborts on a broken invariant and returns the key count. */
size_t dbt_check(const DBTree *t);
void   dbt_print(const DBTree *t);

#endif
