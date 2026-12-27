CC ?= cc
CFLAGS ?= -std=c11 -g -Wall -Wextra -fsanitize=address,undefined
MAX_KEYS ?= 4
SEED ?= 1

# Always rebuilds, so changing MAX_KEYS takes effect.
test:
	$(CC) $(CFLAGS) -DBPT_MAX_KEYS=$(MAX_KEYS) bptree.c test.c -o test_bptree
	./test_bptree $(SEED)

clean:
	rm -rf test_bptree test_bptree.dSYM

.PHONY: test clean
