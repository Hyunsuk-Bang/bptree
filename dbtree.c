/*
 * B+ tree on disk.
 *
 * Every Node here is a local COPY of a page. The rule for all of this file:
 * whoever changes a node saves it before returning.
 */
#include "dbtree.h"
#include "node.h"
#include "pager.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct DBTree {
    Pager *pager;
};

typedef struct {
    int64_t sep;
    PageId  right; /* NO_PAGE if there was no split */
} Split;

#define TODO(what)                                                         \
    do {                                                                   \
        fprintf(stderr, "%s:%d: TODO: %s\n", __FILE__, __LINE__, (what));  \
        exit(2);                                                           \
    } while (0)

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: invariant broken: %s\n", __FILE__,     \
                    __LINE__, #cond);                                      \
            abort();                                                       \
        }                                                                  \
    } while (0)

/* ---- one node: carried over from bptree.c ----------------------------- */

/* These only touch the copy they are given. The caller loads and saves. */

static uint32_t lower_bound(const Node *n, int64_t key)
{
    uint32_t l = 0;
    uint32_t r = n->nkeys;
    while (l < r) {
        uint32_t mid = (l + r) / 2;
        if (n->keys[mid] < key) {
            l = mid + 1;
        } else {
            r = mid;
        }
    }
    return l;
}

static uint32_t child_index(const Node *n, int64_t key)
{
    uint32_t i = lower_bound(n, key);
    if (i == n->nkeys || key < n->keys[i]) return i;
    return i + 1;
}

static void leaf_insert_at(Node *n, uint32_t i, int64_t key, int64_t value)
{
    CHECK(n->leaf);
    CHECK(n->nkeys <= BPT_MAX_KEYS);

    memmove(n->keys + i + 1, n->keys + i, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->values + i + 1, n->values + i, (n->nkeys - i) * sizeof(n->values[0]));
    n->keys[i] = key;
    n->values[i] = value;
    n->nkeys++;
}

static void internal_insert_at(Node *n, uint32_t i, Split s)
{
    CHECK(!n->leaf);
    CHECK(n->nkeys <= BPT_MAX_KEYS);
    CHECK(s.right != NO_PAGE);

    memmove(n->keys + i + 1, n->keys + i, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->children + i + 2, n->children + i + 1, (n->nkeys - i) * sizeof(n->children[0]));
    n->keys[i] = s.sep;
    n->children[i + 1] = s.right;
    n->nkeys++;
}

/* ---- open and close --------------------------------------------------- */

/*
 * TODO 1. Open the file and make sure the tree has a root.
 *   - pager_open can return NULL: return NULL too
 *   - allocate the DBTree and store the pager in it
 *   - a new file has pager_root == NO_PAGE: node_alloc an empty leaf and
 *     pager_set_root it. In an existing file the root is already there
 */
DBTree *dbt_open(const char *path)
{
    Pager *p = pager_open(path);
    if(p == NULL) return NULL;

    DBTree *dbt = calloc(1, sizeof(*dbt));
    CHECK(dbt != NULL);
    dbt->pager = p;

    if(pager_root(p) == NO_PAGE) {
        Node n;
        PageId id = node_alloc(p, true, &n);
        pager_set_root(p, id);
    }
    return dbt;
}

/*
 * TODO 2. Close the pager and free the DBTree. NULL is allowed.
 */
void dbt_close(DBTree *t)
{
    if (t == NULL) return;
    pager_close(t->pager);
    free(t);
}

/* ---- search ----------------------------------------------------------- */

/*
 * TODO 3. Load the leaf that would contain key into *n.
 *   - start by loading the root page
 *   - while *n is not a leaf, load the right child over it
 */
static void find_leaf(const DBTree *t, int64_t key, Node *n)
{
    node_load(t->pager, pager_root(t->pager), n);
    while (!n->leaf) {
        uint32_t ci = child_index(n, key);
        node_load(t->pager, n->children[ci], n);
    }
}

/*
 * TODO 4. As in bptree.c, but the leaf is a local Node filled by find_leaf.
 */
bool dbt_get(const DBTree *t, int64_t key, int64_t *value)
{
    Node leaf;
    find_leaf(t, key, &leaf);
    uint32_t i = lower_bound(&leaf, key);
    if (i == leaf.nkeys || leaf.keys[i] != key) return false;
    if (value != NULL) *value = leaf.values[i];
    return true;
}

/*
 * TODO 5. As in bptree.c, except for moving to the next leaf:
 *   - next is a page id, so load it; stop when it is NO_PAGE
 */
void dbt_scan(const DBTree *t, int64_t lo, int64_t hi, bpt_scan_fn fn,
              void *ctx)
{
    CHECK(t != NULL);
    CHECK(t->pager != NULL);

    Node node;
    find_leaf(t, lo, &node);
    uint32_t i = lower_bound(&node, lo);

    while (true) {
        if(i == node.nkeys) {
            if (node.next == NO_PAGE) return;
            node_load(t->pager, node.next, &node);
            i = 0;
            continue;
        }
        if (node.keys[i] > hi) return;
        if (!fn(node.keys[i], node.values[i], ctx)) return;
        i++;
    }
}

/* ---- insert ----------------------------------------------------------- */

/*
 * TODO 8. *n is a leaf with BPT_MAX_KEYS + 1 keys, and belongs in page id.
 *   - node_alloc the right half; it gives you both its page id and its Node
 *   - move the upper half over and fix both next links, now page ids
 *   - TWO nodes changed: save both
 *   - return the separator and the right half's page id
 */
static Split split_leaf(Pager *p, PageId id, Node *n)
{
    Node nn;
    PageId nn_id = node_alloc(p, true, &nn);

    uint32_t split_idx = n->nkeys / 2;
    nn.nkeys = n->nkeys - split_idx;
    memcpy(nn.keys, n->keys + split_idx, nn.nkeys * sizeof(n->keys[0]));
    memcpy(nn.values, n->values + split_idx, nn.nkeys * sizeof(n->values[0]));

    nn.next = n->next;
    n->next = nn_id;
    n->nkeys = split_idx;

    node_save(p, nn_id, &nn);
    node_save(p, id, n);
    return (Split){nn.keys[0], nn_id};
}

/*
 * TODO 9. The same for an internal node: push the separator up, no next links,
 * and save both halves.
 */
static Split split_internal(Pager *p, PageId id, Node *n)
{
    Node nn;
    PageId nn_id = node_alloc(p, false, &nn);

    uint32_t split_idx = n->nkeys / 2;
    int64_t sep = n->keys[split_idx];
    nn.nkeys = n->nkeys - split_idx - 1;
    memcpy(nn.keys, n->keys + split_idx + 1, nn.nkeys * sizeof(n->keys[0]));
    memcpy(nn.children, n->children + split_idx + 1, (nn.nkeys + 1) * sizeof(n->children[0]));
    n->nkeys = split_idx;

    node_save(p, nn_id, &nn);
    node_save(p, id, n);
    return (Split){sep, nn_id};
}

/*
 * TODO 6. Insert under the node in page id.
 *   - load it into a local Node first
 *   - leaf: overwrite or leaf_insert_at, as before
 *   - internal: recurse with the child's page id; if it split,
 *     internal_insert_at
 *   - if the node changed: when it overflows, return split_*(), which saves
 *     it; otherwise node_save it yourself
 */
static Split insert_rec(Pager *p, PageId id, int64_t key, int64_t value)
{
    Split s = {0, NO_PAGE};
    Node node;
    node_load(p, id, &node);
    if (node.leaf) {
        int i = lower_bound(&node, key);
        if (i < node.nkeys && node.keys[i] == key) {
            node.values[i] = value;
            node_save(p, id, &node);
            return s;
        }
        leaf_insert_at(&node, i, key, value);
        if (node.nkeys > BPT_MAX_KEYS) return split_leaf(p, id, &node);
        node_save(p, id, &node);
        return s;
    }
    uint32_t ci = child_index(&node, key);
    Split cs = insert_rec(p, node.children[ci], key, value);
    if (cs.right == NO_PAGE) return s;
    internal_insert_at(&node, ci, cs);
    if (node.nkeys > BPT_MAX_KEYS) return split_internal(p, id, &node);
    node_save(p, id, &node);
    return s;
}

/*
 * TODO 7. Insert at the root. If it split, node_alloc a new internal root,
 * fill it in, SAVE it, then pager_set_root.
 */
void dbt_insert(DBTree *t, int64_t key, int64_t value)
{
    Split s = insert_rec(t->pager, pager_root(t->pager), key, value);
    if (s.right != NO_PAGE) {
        Node nr;
        PageId nr_id = node_alloc(t->pager, false, &nr);
        nr.nkeys = 1;
        nr.keys[0] = s.sep;
        nr.children[0] = pager_root(t->pager);
        nr.children[1] = s.right;
        node_save(t->pager, nr_id, &nr);
        pager_set_root(t->pager, nr_id);
    }
}

/* ---- debugging -------------------------------------------------------- */

typedef struct {
    int      leaf_depth; /* -1 until the first leaf */
    PageId   expected;   /* the previous leaf's next */
    size_t   keys;
    uint32_t nodes;
} CheckState;

/* Every key under the node must satisfy *lo <= key < *hi; NULL: unbounded. */
static void check_node(Pager *p, PageId id, bool is_root, int depth,
                       const int64_t *lo, const int64_t *hi, CheckState *st)
{
    Node n;
    node_load(p, id, &n);
    st->nodes++;
    CHECK(st->nodes < pager_npages(p)); /* also stops on a cycle */
    CHECK(is_root || n.nkeys >= BPT_MIN_KEYS);
    for (uint32_t i = 0; i < n.nkeys; i++) {
        CHECK(i == 0 || n.keys[i - 1] < n.keys[i]);
        CHECK(!lo || n.keys[i] >= *lo);
        CHECK(!hi || n.keys[i] < *hi);
    }

    if (n.leaf) {
        CHECK(st->leaf_depth == -1 || st->leaf_depth == depth);
        CHECK(st->leaf_depth == -1 || st->expected == id);
        st->leaf_depth = depth;
        st->expected = n.next;
        st->keys += n.nkeys;
        return;
    }

    CHECK(n.nkeys >= 1);
    for (uint32_t i = 0; i <= n.nkeys; i++)
        check_node(p, n.children[i], false, depth + 1,
                   i == 0 ? lo : &n.keys[i - 1],
                   i == n.nkeys ? hi : &n.keys[i], st);
}

size_t dbt_check(const DBTree *t)
{
    CheckState st = {-1, NO_PAGE, 0, 0};
    check_node(t->pager, pager_root(t->pager), true, 0, NULL, NULL, &st);
    CHECK(st.expected == NO_PAGE);
    /* every page is the metadata, a node, or free */
    CHECK(1 + st.nodes + pager_nfree(t->pager) == pager_npages(t->pager));
    return st.keys;
}

static void print_node(Pager *p, PageId id, int depth)
{
    Node n;
    node_load(p, id, &n);
    printf("%*spage %" PRIu32 " %s", depth * 4, "", id,
           n.leaf ? "leaf [" : "node [");
    for (uint32_t i = 0; i < n.nkeys; i++)
        printf("%s%" PRId64, i ? " " : "", n.keys[i]);
    printf("]\n");
    if (!n.leaf)
        for (uint32_t i = 0; i <= n.nkeys; i++)
            print_node(p, n.children[i], depth + 1);
}

void dbt_print(const DBTree *t)
{
    print_node(t->pager, pager_root(t->pager), 0);
}
