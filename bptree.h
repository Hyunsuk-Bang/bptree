#ifndef BPTREE_H
#define BPTREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Tiny on purpose, so splits and merges happen constantly. Must be >= 3. */
#ifndef BPT_MAX_KEYS
#define BPT_MAX_KEYS 4
#endif
#define BPT_MIN_KEYS (BPT_MAX_KEYS / 2) /* does not apply to the root */

typedef struct BPTree BPTree;

/* Return false to stop the scan. */
typedef bool (*bpt_scan_fn)(int64_t key, int64_t value, void *ctx);

BPTree *bpt_new(void);
void    bpt_free(BPTree *t);

bool bpt_get(const BPTree *t, int64_t key, int64_t *value);
void bpt_insert(BPTree *t, int64_t key, int64_t value); /* overwrites */
bool bpt_delete(BPTree *t, int64_t key);                /* false if absent */
void bpt_scan(const BPTree *t, int64_t lo, int64_t hi,  /* lo <= key <= hi */
              bpt_scan_fn fn, void *ctx);

/* Debugging: check() aborts on a broken invariant and returns the key count. */
size_t bpt_check(const BPTree *t);
void   bpt_print(const BPTree *t);

#endif
