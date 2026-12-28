#ifndef PAGER_H
#define PAGER_H

#include <stdint.h>

#define PAGE_SIZE 4096

/* A page's position in the file: page n starts at byte n * PAGE_SIZE. */
typedef uint32_t PageId;

/* Page 0 holds the pager's own metadata, so 0 can mean "no page", like NULL. */
#define NO_PAGE 0

typedef struct Pager Pager;

/* Opens or creates a file. NULL if it can't be opened or isn't one of ours. */
Pager *pager_open(const char *path);
void   pager_close(Pager *p);

/* buf is always PAGE_SIZE bytes. I/O errors end the program. */
void pager_read(Pager *p, PageId id, void *buf);
void pager_write(Pager *p, PageId id, const void *buf);

/* Returns a zeroed page: a freed one if there is any, else a new one. */
PageId pager_alloc(Pager *p);

/* Gives a page back for reuse. The file does not shrink. */
void pager_free(Pager *p, PageId id);

/* The page holding the tree's root; NO_PAGE in a new file. */
PageId pager_root(const Pager *p);
void   pager_set_root(Pager *p, PageId id);

/* Number of pages in the file, including page 0. */
uint32_t pager_npages(const Pager *p);

/* Debugging: walks the free list and returns its length. */
uint32_t pager_nfree(Pager *p);

#endif
