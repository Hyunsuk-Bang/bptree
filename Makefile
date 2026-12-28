CC ?= cc
CFLAGS ?= -std=c11 -g -Wall -Wextra -fsanitize=address,undefined
MAX_KEYS ?= 4
SEED ?= 1
N ?= 500000

# Always rebuilds, so changing MAX_KEYS takes effect.
test:
	$(CC) $(CFLAGS) -DBPT_MAX_KEYS=$(MAX_KEYS) bptree.c test.c -o test_bptree
	./test_bptree $(SEED)

test-pager:
	$(CC) $(CFLAGS) pager.c test_pager.c -o test_pager
	./test_pager $(SEED)

test-node:
	$(CC) $(CFLAGS) -DBPT_MAX_KEYS=$(MAX_KEYS) pager.c node.c test_node.c -o test_node
	./test_node $(SEED)

test-dbtree:
	$(CC) $(CFLAGS) -DBPT_MAX_KEYS=$(MAX_KEYS) pager.c node.c dbtree.c test_dbtree.c -o test_dbtree
	./test_dbtree $(SEED)

# Optimized, without sanitizers, and with nodes that fill a page.
bench:
	$(CC) -std=c11 -O2 -Wall -Wextra -DBPT_MAX_KEYS=254 bptree.c node.c dbtree.c bench.c -o bench
	./bench $(N)

clean:
	rm -rf test_bptree test_pager test_node test_dbtree bench *.dSYM test_pager.db test_node.db test_dbtree.db bench.db

.PHONY: test test-pager test-node test-dbtree bench clean
