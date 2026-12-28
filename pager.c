#define _POSIX_C_SOURCE 200809L
#include "pager.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAGIC 0x42505431u

typedef struct {
    uint32_t magic;
    uint32_t npages;
    PageId   root;
    PageId   free_head; /* first free page, or NO_PAGE */
} Meta;

struct Pager {
    int  fd;
    Meta meta;
};

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__,         \
                    __LINE__, #cond);                                      \
            abort();                                                       \
        }                                                                  \
    } while (0)

static void die(const char *what)
{
    perror(what);
    exit(1);
}

void pager_read(Pager *p, PageId id, void *buf)
{
    CHECK(p != NULL);
    CHECK(id < p->meta.npages);

    ssize_t n = pread(p->fd, buf, PAGE_SIZE, (off_t)id * PAGE_SIZE);
    if(n != PAGE_SIZE) die("pread");
}

void pager_write(Pager *p, PageId id, const void *buf)
{
    CHECK(p != NULL);
    CHECK(id < p->meta.npages);

    ssize_t n = pwrite(p->fd, buf, PAGE_SIZE, (off_t)id * PAGE_SIZE);
    if(n != PAGE_SIZE) die("pwrite");
}

static void meta_write(Pager *p)
{
    char buf[PAGE_SIZE] = {0};
    memcpy(buf, &(p->meta), sizeof(p->meta));
    pager_write(p, 0, buf);
}

Pager *pager_open(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return NULL;

    Pager *p = calloc(1, sizeof(*p));
    if (p == NULL) die("calloc");
    p->fd = fd;

    struct stat st;
    if (fstat(fd, &st) < 0) die("fstat");

    if (st.st_size == 0) {
        p->meta = (Meta){MAGIC, 1, NO_PAGE, NO_PAGE};
        meta_write(p);
        return p;
    }

    if (st.st_size >= PAGE_SIZE) {
        char buf[PAGE_SIZE];
        p->meta.npages = 1;
        pager_read(p, 0, buf);
        memcpy(&p->meta, buf, sizeof(p->meta));
        if (p->meta.magic == MAGIC) return p;
    }

    close(fd);
    free(p);
    return NULL;
}

void pager_close(Pager *p)
{
    if (p == NULL) return;

    close(p->fd);
    free(p);
}

PageId pager_alloc(Pager *p)
{
    if (p->meta.free_head != NO_PAGE) {
        PageId id = p->meta.free_head;
        char page[PAGE_SIZE];
        pager_read(p, id, page);
        memcpy(&p->meta.free_head, page, sizeof(PageId));
        meta_write(p);

        memset(page, 0, PAGE_SIZE);
        pager_write(p, id, page);
        return id;
    }

    char buf[PAGE_SIZE] = {0};
    PageId new_id = p->meta.npages++;
    pager_write(p, new_id, buf);
    meta_write(p);
    return new_id;
}

void pager_free(Pager *p, PageId id)
{
    CHECK(id != NO_PAGE);
    CHECK(id != p->meta.root);

    char page[PAGE_SIZE] = {0};
    memcpy(page, &p->meta.free_head, sizeof(PageId));
    pager_write(p, id, page);

    p->meta.free_head = id;
    meta_write(p);
}

uint32_t pager_nfree(Pager *p)
{
    uint32_t n = 0;
    PageId id = p->meta.free_head;
    while (id != NO_PAGE) {
        CHECK(++n < p->meta.npages); /* more than that means a cycle */
        char buf[PAGE_SIZE];
        pager_read(p, id, buf);
        memcpy(&id, buf, sizeof(id));
    }
    return n;
}

PageId pager_root(const Pager *p)
{
    return p->meta.root;
}

void pager_set_root(Pager *p, PageId id)
{
    CHECK(id < p->meta.npages);
    p->meta.root = id;
    meta_write(p);
}

uint32_t pager_npages(const Pager *p)
{
    return p->meta.npages;
}
