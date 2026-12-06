/* include/tsos/mem.h : kernel heap, 4 KiB page pool, fixed-size object pools */
#ifndef TSOS_MEM_H
#define TSOS_MEM_H

#include <tsos/types.h>

struct heap_stats {
    uint32_t total;          /* arena size */
    uint32_t used;           /* payload bytes in use */
    uint32_t free;           /* payload bytes free */
    uint32_t largest_free;
    uint32_t used_blocks;
    uint32_t free_blocks;
};

void  heap_init(void);
void *kmalloc(size_t n);                     /* 8-byte aligned; NULL when exhausted */
void *kzalloc(size_t n);
void  kfree(void *p);
void  heap_get_stats(struct heap_stats *s);
int   heap_check(void);                      /* walks the arena; returns the number of problems found */

#define PAGE_SIZE  4096u
void    *page_alloc(void);                   /* zeroed, 4 KiB aligned; NULL when exhausted */
void     page_free(void *p);
unsigned page_free_count(void);

struct pool {
    void    *free_list;
    uint32_t obj_size, count, avail;
};
void  pool_init(struct pool *p, void *mem, uint32_t obj_size, uint32_t count);
void *pool_alloc(struct pool *p);
void  pool_free(struct pool *p, void *obj);

#endif /* TSOS_MEM_H */
