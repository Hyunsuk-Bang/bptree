/*
 * In-memory B+ tree.
 *
 * children[i] holds keys < keys[i]; children[i + 1] holds keys >= keys[i].
 */
#include "bptree.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(BPT_MAX_KEYS >= 3, "BPT_MAX_KEYS must be at least 3");

typedef struct Node Node;
struct Node {
    bool leaf;
    int  nkeys;
    /* One spare slot each: insert first (overflowing by one), then split. */
    int64_t keys[BPT_MAX_KEYS + 1];
    union {
        Node *children[BPT_MAX_KEYS + 2]; /* internal: nkeys + 1 used */
        struct {
            int64_t values[BPT_MAX_KEYS + 1];
            Node   *next;
        };                                /* leaf */
    };
};

struct BPTree {
    Node *root;
};

/* Reported by a node that split, so its parent can link in the new node. */
typedef struct {
    int64_t sep;
    Node   *right; /* NULL if there was no split */
} Split;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: invariant broken: %s\n", __FILE__,     \
                    __LINE__, #cond);                                      \
            abort();                                                       \
        }                                                                  \
    } while (0)

/* ---- nodes ------------------------------------------------------------ */

static Node *node_new(bool leaf)
{
    Node *n = calloc(1, sizeof *n);
    if (!n) {
        perror("calloc");
        exit(1);
    }
    n->leaf = leaf;
    return n;
}

static void node_free(Node *n)
{
    if (!n->leaf)
        for (int i = 0; i <= n->nkeys; i++)
            node_free(n->children[i]);
    free(n);
}

BPTree *bpt_new(void)
{
    BPTree *t = malloc(sizeof *t);
    if (!t) {
        perror("malloc");
        exit(1);
    }
    t->root = node_new(true);
    return t;
}

void bpt_free(BPTree *t)
{
    if (!t)
        return;
    node_free(t->root);
    free(t);
}

/* ---- search ----------------------------------------------------------- */

/* First i with keys[i] >= key, or nkeys. */
static int lower_bound(const Node *n, int64_t key)
{
    CHECK(n != NULL);
    if (n->nkeys == 0) return 0;

    int l = 0;
    int r = n->nkeys;
    while (l < r) {
        int mid = (l + r) / 2;
        if (n->keys[mid] == key) {
            return mid;
        }
        if (n->keys[mid] > key) {
            r = mid;
        }
        if (n->keys[mid] < key)  {
            l  = mid + 1;
        }
    }
    return l;
}

/* First i with keys[i] > key: an exact match goes right. */
static int child_index(const Node *n, int64_t key)
{
    int i = lower_bound(n, key);
    if (i == n->nkeys || key < n->keys[i]) return i;
    return i + 1;
}

static Node *find_leaf(const BPTree *t, int64_t key)
{
    Node *curr = t->root;
    while (!curr->leaf) {
        int ci = child_index(curr, key);
        curr = curr->children[ci];
    }
    return curr;
}

bool bpt_get(const BPTree *t, int64_t key, int64_t *value)
{
    Node *ln = find_leaf(t, key);
    int i = lower_bound(ln, key);
    if (i == ln->nkeys || ln->keys[i] != key) {
        return false;
    }

    if (value != NULL) {
        *value = ln->values[i];
    }
    return true;
}

void bpt_scan(const BPTree *t, int64_t lo, int64_t hi, bpt_scan_fn fn,
              void *ctx)
{
    Node *node= find_leaf(t, lo);
    int i = lower_bound(node, lo);

    while (node != NULL) {
        if(i == node->nkeys) {
            node = node->next;
            i = 0;
            continue;
        }
        if (node->keys[i] > hi) return;
        if (!fn(node->keys[i], node->values[i], ctx)) return;
        i++;
    }
}

/* ---- insert ----------------------------------------------------------- */

static void leaf_insert_at(Node *n, int i, int64_t key, int64_t value)
{
    CHECK(n->leaf);
    CHECK(n->nkeys <= BPT_MAX_KEYS);

    memmove(n->keys + i + 1, n->keys + i, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->values + i + 1, n->values + i, (n->nkeys -i) * sizeof(n->values[0]));
    n->keys[i] = key;
    n->values[i] = value;
    n->nkeys++;
}

/* Copies the separator up: it also stays in the right leaf. */
static Split split_leaf(Node *n)
{
    Split s = {0, NULL};

    Node *nn = node_new(true);
    int split_idx = n->nkeys/2;
    nn->nkeys = n->nkeys - split_idx;
    memmove(nn->keys, n->keys + split_idx, sizeof(n->keys[0]) * (n->nkeys - split_idx));
    memmove(nn->values, n->values + split_idx, sizeof(n->values[0]) * (n->nkeys - split_idx));

    nn->next = n->next;
    n->next = nn;

    s.sep = nn->keys[0];
    s.right = nn;

    n->nkeys = split_idx;
    return s;
}

static void internal_insert_at(Node *n, int i, Split s)
{
    CHECK(!n->leaf);
    CHECK(n->nkeys <= BPT_MAX_KEYS);
    CHECK(s.right != NULL);

    memmove(n->keys + i + 1, n->keys + i, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->children + i + 2, n->children + i + 1, (n->nkeys - i) * sizeof(n->children[0]));
    n->keys[i] = s.sep;
    n->children[i+1] = s.right;
    n->nkeys++;
}

/* Pushes the separator up: it ends up in neither half. */
static Split split_internal(Node *n)
{
    Split s = {0, NULL};
    Node *nn = node_new(false);

    int split_idx = n->nkeys/2;
    nn->nkeys = n->nkeys - split_idx - 1;
    memmove(nn->keys, n->keys + split_idx + 1, sizeof(n->keys[0]) * (n->nkeys - split_idx - 1));
    memmove(nn->children, n->children + split_idx + 1, sizeof(n->children[0]) * (n->nkeys - split_idx));

    s.sep = n->keys[split_idx];
    s.right = nn;

    n->nkeys = split_idx;
    return s;
}

static Split insert_rec(Node *n, int64_t key, int64_t value)
{
    Split s = {0, NULL};
    if (n->leaf) {
        int i = lower_bound(n, key);
        if (i < n->nkeys && n->keys[i] == key) {
            n->values[i] = value;
            return s;
        }
        leaf_insert_at(n, i, key, value);
        if (n->nkeys > BPT_MAX_KEYS) return split_leaf(n);
        return s;
    }
    int ci = child_index(n, key);
    Split cs = insert_rec(n->children[ci], key, value);
    if (cs.right == NULL) return s;
    internal_insert_at(n, ci, cs);
    if (n->nkeys > BPT_MAX_KEYS) return split_internal(n);
    return s;
}

void bpt_insert(BPTree *t, int64_t key, int64_t value)
{
    Node *root = t->root;
    Split s = insert_rec(root, key, value);
    if (s.right != NULL) {
        Node *nr = node_new(false);
        nr->nkeys = 1;
        nr->keys[0] = s.sep;
        nr->children[0] = root;
        nr->children[1] = s.right;
        t->root = nr;
    }
}

/* ---- delete ----------------------------------------------------------- */

static void leaf_remove_at(Node *n, int i)
{
    CHECK(n->leaf);
    CHECK(i >= 0 && i < n->nkeys);

    n->nkeys--;
    memmove(n->keys + i, n->keys + i + 1, (n->nkeys - i) * sizeof(n->keys[0]));
    memmove(n->values + i, n->values + i + 1, (n->nkeys - i) * sizeof(n->values[0]));
}

static void borrow_from_left(Node *p, int i)
{
    Node *child = p->children[i];
    Node *left_child = i > 0 ? p->children[i-1] : NULL;

    CHECK(child != NULL);
    CHECK(left_child != NULL);

    if (child->leaf) {
        memmove(child->keys+1, child->keys, child->nkeys * sizeof(child->keys[0]));
        memmove(child->values+1, child->values, child->nkeys * sizeof(child->values[0]));

        child->keys[0] = left_child->keys[left_child->nkeys-1];
        child->values[0] = left_child->values[left_child->nkeys-1];

        left_child->nkeys--;
        child->nkeys++;

        p->keys[i-1] = child->keys[0];
    } else {
        memmove(child->keys+1, child->keys, child->nkeys * sizeof(child->keys[0]));
        memmove(child->children+1, child->children, (child->nkeys + 1) * sizeof(child->children[0]));

        child->keys[0] = p->keys[i-1];
        child->children[0] = left_child->children[left_child->nkeys];
        p->keys[i-1] = left_child->keys[left_child->nkeys-1];

        left_child->nkeys--;
        child->nkeys++;
    }
}

static void borrow_from_right(Node *p, int i)
{
    Node *child = p->children[i];
    Node *right_child = i < p->nkeys ? p->children[i + 1] : NULL;

    CHECK(child != NULL);
    CHECK(right_child != NULL);

    if (child->leaf) {
        int64_t k = right_child->keys[0];
        int64_t v = right_child->values[0];
        memmove(right_child->keys, right_child->keys + 1, (right_child->nkeys - 1) * sizeof(right_child->keys[0]));
        memmove(right_child->values, right_child->values + 1, (right_child->nkeys - 1) * sizeof(right_child->keys[0]));
        right_child->nkeys--;

        child->keys[child->nkeys] = k;
        child->values[child->nkeys] = v;
        child->nkeys++;

        p->keys[i] = right_child->keys[0];
    } else {
        child->keys[child->nkeys] = p->keys[i];
        child->nkeys++;
        child->children[child->nkeys] = right_child->children[0];

        p->keys[i] = right_child->keys[0];
        memmove(right_child->keys, right_child->keys + 1, (right_child->nkeys - 1) * sizeof(right_child->keys[0]));
        memmove(right_child->children, right_child->children + 1, (right_child->nkeys) * sizeof(right_child->children[0]));
        right_child->nkeys--;
    }
}

/* Merges children[i + 1] into children[i]. */
static void merge_children(Node *p, int i)
{
    Node *child = p->children[i];
    Node *right_child = p->children[i+1];

    if (child->leaf) {
        memmove(child->keys + child->nkeys, right_child->keys, sizeof(right_child->keys[0]) * right_child->nkeys);
        memmove(child->values + child->nkeys, right_child->values, sizeof(right_child->values[0]) * right_child->nkeys);
        child->nkeys += right_child->nkeys;
        child->next = right_child->next;
    } else {
        memmove(child->keys + child->nkeys + 1, right_child->keys, sizeof(right_child->keys[0]) * right_child->nkeys);
        memmove(child->children + child->nkeys + 1, right_child->children, sizeof(right_child->children[0]) * (right_child->nkeys + 1));
        child->keys[child->nkeys] = p->keys[i];
        child->nkeys += right_child->nkeys + 1;
    }

    int after = p->nkeys - i - 1;
    memmove(p->keys + i, p->keys + i + 1, sizeof(p->keys[0]) * after);
    memmove(p->children + i + 1, p->children + i + 2, sizeof(p->children[0]) * after);
    p->nkeys--;
    free(right_child);
}

static void fix_child(Node *p, int i)
{
    Node *lc = i > 0 ? p->children[i-1] : NULL;
    Node *rc = i < p->nkeys ? p->children[i + 1] : NULL;
    if(lc && lc->nkeys - 1 >= BPT_MIN_KEYS) {
        borrow_from_left(p, i);
    } else if (rc && rc->nkeys - 1 >= BPT_MIN_KEYS) {
        borrow_from_right(p, i);
    } else if (lc) {
        merge_children(p, i-1);
    } else {
        merge_children(p, i);
    }
}

static bool delete_rec(Node *n, int64_t key)
{
    if (n->leaf) {
        int i = lower_bound(n, key);
        if (i < n->nkeys && n->keys[i] == key) {
            leaf_remove_at(n, i);
            return true;
        }
        return false;
    }

    int ci = child_index(n, key);
    bool found = delete_rec(n->children[ci], key);
    if (n->children[ci]->nkeys < BPT_MIN_KEYS) {
        fix_child(n, ci);
    }
    return found;
}

bool bpt_delete(BPTree *t, int64_t key)
{
    Node *root = t->root;

    bool found = delete_rec(root, key);
    if (!root->leaf && root->nkeys == 0) {
        Node *new_root = root->children[0];
        t->root = new_root;
        free(root);
    }
    return found;
}

/* ---- debugging -------------------------------------------------------- */

typedef struct {
    int         leaf_depth; /* -1 until the first leaf */
    const Node *prev_leaf;
    size_t      count;
} CheckState;

/* Every key under n must satisfy *lo <= key < *hi; NULL means unbounded. */
static void check_node(const Node *n, bool is_root, int depth,
                       const int64_t *lo, const int64_t *hi, CheckState *st)
{
    CHECK(n->nkeys <= BPT_MAX_KEYS);
    CHECK(is_root || n->nkeys >= BPT_MIN_KEYS);
    for (int i = 0; i < n->nkeys; i++) {
        CHECK(i == 0 || n->keys[i - 1] < n->keys[i]);
        CHECK(!lo || n->keys[i] >= *lo);
        CHECK(!hi || n->keys[i] < *hi);
    }

    if (n->leaf) {
        CHECK(st->leaf_depth == -1 || st->leaf_depth == depth);
        CHECK(!st->prev_leaf || st->prev_leaf->next == n);
        st->leaf_depth = depth;
        st->prev_leaf = n;
        st->count += (size_t)n->nkeys;
        return;
    }

    CHECK(n->nkeys >= 1);
    for (int i = 0; i <= n->nkeys; i++)
        check_node(n->children[i], false, depth + 1,
                   i == 0 ? lo : &n->keys[i - 1],
                   i == n->nkeys ? hi : &n->keys[i], st);
}

size_t bpt_check(const BPTree *t)
{
    CheckState st = {-1, NULL, 0};
    check_node(t->root, true, 0, NULL, NULL, &st);
    CHECK(st.prev_leaf->next == NULL);
    return st.count;
}

static void print_node(const Node *n, int depth)
{
    printf("%*s%s", depth * 4, "", n->leaf ? "leaf [" : "node [");
    for (int i = 0; i < n->nkeys; i++)
        printf("%s%" PRId64, i ? " " : "", n->keys[i]);
    printf("]\n");
    if (!n->leaf)
        for (int i = 0; i <= n->nkeys; i++)
            print_node(n->children[i], depth + 1);
}

void bpt_print(const BPTree *t)
{
    print_node(t->root, 0);
}
