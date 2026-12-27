# bptree

A small in-memory B+ tree in C, with search, range scans, insert and delete.
Written to learn how database indexes work.

The code is explained step by step in
[Building a B+ tree in C](https://hyunsuk-bang.github.io/posts/bplus-tree/).

## Usage

```c
#include "bptree.h"

BPTree *t = bpt_new();
bpt_insert(t, 1, 100);

int64_t value;
if (bpt_get(t, 1, &value)) { /* value == 100 */ }

bpt_delete(t, 1);
bpt_free(t);
```

Keys and values are `int64_t`. See `bptree.h` for the full API.

## Tests

```
make test
make test MAX_KEYS=3 SEED=2
```

The tests run random operations against both the tree and a plain array, and
check the tree's invariants after every operation. `MAX_KEYS` sets the maximum
number of keys per node (at least 3), and `SEED` changes the random sequence.
They build with AddressSanitizer and UndefinedBehaviorSanitizer.

## Files

- `bptree.h`, `bptree.c`: the tree
- `test.c`: the tests
