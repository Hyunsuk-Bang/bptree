/*
 * B+ tree on disk.
 *
 * Every Node here is a local COPY of a page. The rule for all of this file:
 * whoever changes a node saves it before returning.
 */
#include "dbtree.h"
#include "bptree.h"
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

void dbt_close(DBTree *t)
{
    if (t == NULL) return;
    pager_close(t->pager);
    free(t);
}

/* ---- search ----------------------------------------------------------- */

static void find_leaf(const DBTree *t, int64_t key, Node *n)
{
    node_load(t->pager, pager_root(t->pager), n);
    while (!n->leaf) {
        uint32_t ci = child_index(n, key);
        node_load(t->pager, n->children[ci], n);
    }
}

bool dbt_get(const DBTree *t, int64_t key, int64_t *value)
{
    Node leaf;
    find_leaf(t, key, &leaf);
    uint32_t i = lower_bound(&leaf, key);
    if (i == leaf.nkeys || leaf.keys[i] != key) return false;
    if (value != NULL) *value = leaf.values[i];
    return true;
}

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

static Split insert_rec(Pager *p, PageId id, int64_t key, int64_t value)
{
    Split s = {0, NO_PAGE};
    Node node;
    node_load(p, id, &node);
    if (node.leaf) {
        uint32_t i = lower_bound(&node, key);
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

/* ---- delete ----------------------------------------------------------- */

static void leaf_remove_at(Node *n, uint32_t i)
{
    CHECK(n->leaf);
    CHECK(i < n->nkeys);

    n->nkeys--;
    memmove(n->keys + i, n->keys + i + 1, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->values + i, n->values + i + 1, (n->nkeys - i) * sizeof(n->values[0]));
}

/*
 * The next three change the parent and two of its children, and save them all.
 * *parent is the caller's copy of page parent_id; it is updated too.
 */

static void borrow_from_left(Pager *p, PageId parent_id, Node *parent,
                             uint32_t i)
{
    CHECK(i > 0);
    Node left, child;
    node_load(p, parent->children[i - 1], &left);
    node_load(p, parent->children[i], &child);

    memmove(child.keys + 1, child.keys, child.nkeys * sizeof(child.keys[0]));
    if (child.leaf) {
        memmove(child.values + 1, child.values, child.nkeys * sizeof(child.values[0]));
        child.keys[0] = left.keys[left.nkeys - 1];
        child.values[0] = left.values[left.nkeys - 1];
        parent->keys[i - 1] = child.keys[0];
    } else {
        memmove(child.children + 1, child.children, (child.nkeys + 1) * sizeof(child.children[0]));
        child.keys[0] = parent->keys[i - 1];
        child.children[0] = left.children[left.nkeys];
        parent->keys[i - 1] = left.keys[left.nkeys - 1];
    }
    left.nkeys--;
    child.nkeys++;

    node_save(p, parent->children[i - 1], &left);
    node_save(p, parent->children[i], &child);
    node_save(p, parent_id, parent);
}

static void borrow_from_right(Pager *p, PageId parent_id, Node *parent,
                              uint32_t i)
{
    CHECK(i < parent->nkeys);
    Node child, right;
    node_load(p, parent->children[i], &child);
    node_load(p, parent->children[i + 1], &right);

    if (child.leaf) {
        child.keys[child.nkeys] = right.keys[0];
        child.values[child.nkeys] = right.values[0];
        memmove(right.values, right.values + 1, (right.nkeys - 1) * sizeof(right.values[0]));
        parent->keys[i] = right.keys[1];
    } else {
        child.keys[child.nkeys] = parent->keys[i];
        child.children[child.nkeys + 1] = right.children[0];
        memmove(right.children, right.children + 1, right.nkeys * sizeof(right.children[0]));
        parent->keys[i] = right.keys[0];
    }
    memmove(right.keys, right.keys + 1, (right.nkeys - 1) * sizeof(right.keys[0]));
    right.nkeys--;
    child.nkeys++;

    node_save(p, parent->children[i], &child);
    node_save(p, parent->children[i + 1], &right);
    node_save(p, parent_id, parent);
}

/* Merges children[i + 1] into children[i] and frees its page. */
static void merge_children(Pager *p, PageId parent_id, Node *parent,
                           uint32_t i)
{
    CHECK(i < parent->nkeys);
    PageId right_id = parent->children[i + 1];
    Node child, right;
    node_load(p, parent->children[i], &child);
    node_load(p, right_id, &right);

    if (child.leaf) {
        memcpy(child.keys + child.nkeys, right.keys, right.nkeys * sizeof(right.keys[0]));
        memcpy(child.values + child.nkeys, right.values, right.nkeys * sizeof(right.values[0]));
        child.nkeys += right.nkeys;
        child.next = right.next;
    } else {
        child.keys[child.nkeys] = parent->keys[i];
        memcpy(child.keys + child.nkeys + 1, right.keys, right.nkeys * sizeof(right.keys[0]));
        memcpy(child.children + child.nkeys + 1, right.children, (right.nkeys + 1) * sizeof(right.children[0]));
        child.nkeys += right.nkeys + 1;
    }

    uint32_t after = parent->nkeys - i - 1;
    memmove(parent->keys + i, parent->keys + i + 1, after * sizeof(parent->keys[0]));
    memmove(parent->children + i + 1, parent->children + i + 2, after * sizeof(parent->children[0]));
    parent->nkeys--;

    node_save(p, parent->children[i], &child);
    node_save(p, parent_id, parent);
    pager_free(p, right_id);
}

static void fix_child(Pager *p, PageId parent_id, Node *parent, uint32_t i)
{
    bool has_left = i > 0;
    bool has_right = i < parent->nkeys;
    Node left_child;
    Node right_child;
    if (has_left) node_load(p, parent->children[i-1], &left_child);
    if (has_right) node_load(p, parent->children[i+1], &right_child);

    if(has_left && left_child.nkeys - 1 >= BPT_MIN_KEYS) {
        borrow_from_left(p, parent_id, parent, i);
    } else if (has_right && right_child.nkeys - 1 >= BPT_MIN_KEYS) {
        borrow_from_right(p, parent_id, parent, i);
    } else if (has_left) {
        merge_children(p, parent_id, parent, i-1);
    } else {
        merge_children(p, parent_id, parent, i);
    }
}

static bool delete_rec(Pager *p, PageId id, int64_t key)
{
    Node node;
    node_load(p, id, &node);
    if (node.leaf) {
        uint32_t i = lower_bound(&node, key);
        if (i < node.nkeys && node.keys[i] == key) {
            leaf_remove_at(&node, i);
            node_save(p, id, &node);
            return true;
        }
        return false;
    }

    int ci = child_index(&node, key);
    bool found = delete_rec(p, node.children[ci], key);

    Node child_node;
    node_load(p, node.children[ci], &child_node);
    if(child_node.nkeys < BPT_MIN_KEYS) {
        fix_child(p, id, &node, ci);
    }
    return found;
}

bool dbt_delete(DBTree *t, int64_t key)
{
    bool found = delete_rec(t->pager, pager_root(t->pager), key);
    if (found) {
        Node root;
        node_load(t->pager, pager_root(t->pager), &root);
        if (!root.leaf && root.nkeys == 0) {
            PageId root_id = pager_root(t->pager);
            pager_set_root(t->pager, root.children[0]);
            pager_free(t->pager, root_id);
        }
    }
    return found;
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
