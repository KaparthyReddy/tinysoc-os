/* kernel/heap.c : kernel heap (first fit, split, coalesce), 4 KiB page pool, object pools.
 *
 * Block layout: [hdr 8 bytes][payload]. hdr.size = payload bytes | USED(bit 0),
 * hdr.prev = payload bytes of the previous physical block (0 for the first block).
 * An always-used zero-size sentinel header ends the arena. */
#include <tsos/mem.h>
#include <tsos/sync.h>
#include <tsos/config.h>
#include <tsos/klib.h>

struct hdr { uint32_t size; uint32_t prev; };

#define USED  1u
#define HDR   ((uint32_t)sizeof(struct hdr))

static uint8_t arena[CONFIG_HEAP_SIZE] __attribute__((aligned(8)));
static struct hdr *first;
static uint32_t used_bytes;
static uint32_t heap_errors;

static inline uint32_t bsize(const struct hdr *h) { return h->size & ~USED; }
static inline bool     bused(const struct hdr *h) { return (h->size & USED) != 0; }
static inline struct hdr *next_of(struct hdr *h) { return (struct hdr *)((uint8_t *)h + HDR + bsize(h)); }
static inline struct hdr *prev_of(struct hdr *h) { return (struct hdr *)((uint8_t *)h - HDR - h->prev); }

void heap_init(void)
{
    first = (struct hdr *)arena;
    first->size = CONFIG_HEAP_SIZE - 2 * HDR;          /* one big free block */
    first->prev = 0;
    struct hdr *end = next_of(first);                  /* sentinel */
    end->size = 0 | USED;
    end->prev = bsize(first);
    used_bytes = 0;
    heap_errors = 0;
}

void *kmalloc(size_t n)
{
    if (n == 0) n = 1;
    n = ALIGN_UP(n, 8);
    if (n > CONFIG_HEAP_SIZE) return NULL;

    uint32_t f = critical_enter();
    for (struct hdr *h = first; bsize(h) != 0; h = next_of(h)) {
        if (bused(h) || bsize(h) < n) continue;

        if (bsize(h) >= n + HDR + 8) {                 /* split off the tail */
            struct hdr *rest = (struct hdr *)((uint8_t *)h + HDR + n);
            rest->size = bsize(h) - n - HDR;
            rest->prev = n;
            next_of(rest)->prev = rest->size;
            h->size = n;
        }
        h->size |= USED;
        used_bytes += bsize(h);
        critical_exit(f);
        return (uint8_t *)h + HDR;
    }
    critical_exit(f);
    return NULL;
}

void *kzalloc(size_t n)
{
    void *p = kmalloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void kfree(void *p)
{
    if (!p) return;
    struct hdr *h = (struct hdr *)((uint8_t *)p - HDR);

    uint32_t f = critical_enter();
    if ((uint8_t *)h < arena || (uint8_t *)h >= arena + CONFIG_HEAP_SIZE - HDR || !bused(h)) {
        heap_errors++;                                 /* bad pointer or double free */
        critical_exit(f);
        return;
    }
    used_bytes -= bsize(h);
    h->size &= ~USED;

    struct hdr *nx = next_of(h);
    if (!bused(nx)) h->size += HDR + bsize(nx);        /* merge with the next block */
    next_of(h)->prev = bsize(h);

    if (h != first) {
        struct hdr *pv = prev_of(h);
        if (!bused(pv)) {                              /* merge into the previous block */
            pv->size += HDR + bsize(h);
            next_of(pv)->prev = bsize(pv);
        }
    }
    critical_exit(f);
}

void heap_get_stats(struct heap_stats *s)
{
    memset(s, 0, sizeof(*s));
    s->total = CONFIG_HEAP_SIZE;

    uint32_t f = critical_enter();
    for (struct hdr *h = first; bsize(h) != 0; h = next_of(h)) {
        if (bused(h)) {
            s->used += bsize(h);
            s->used_blocks++;
        } else {
            s->free += bsize(h);
            s->free_blocks++;
            if (bsize(h) > s->largest_free) s->largest_free = bsize(h);
        }
    }
    critical_exit(f);
}

int heap_check(void)
{
    int bad = (int)heap_errors;
    uint32_t prev_size = 0;
    bool prev_free = false;
    struct hdr *h;

    uint32_t f = critical_enter();
    for (h = first; bsize(h) != 0; h = next_of(h)) {
        if ((uint8_t *)h < arena || (uint8_t *)h >= arena + CONFIG_HEAP_SIZE) { bad++; break; }
        if (bsize(h) & 7u)            { bad++; break; }
        if (h->prev != prev_size)       bad++;
        if (!bused(h) && prev_free)     bad++;         /* two adjacent free blocks: coalescing failed */
        prev_free = !bused(h);
        prev_size = bsize(h);
    }
    if ((uint8_t *)h != arena + CONFIG_HEAP_SIZE - HDR || !bused(h) || h->prev != prev_size) bad++;
    critical_exit(f);
    return bad;
}

/* ------------------------------------------------------------------ */
/* page pool: 4 KiB aligned pages for IOMMU page tables               */
/* ------------------------------------------------------------------ */
static uint8_t page_pool[CONFIG_PAGE_POOL_PAGES * PAGE_SIZE]
    __attribute__((section(".pagepool"), aligned(4096)));
static uint32_t page_used_mask;

void *page_alloc(void)
{
    uint32_t f = critical_enter();
    for (unsigned i = 0; i < CONFIG_PAGE_POOL_PAGES; i++) {
        if (!(page_used_mask & (1u << i))) {
            page_used_mask |= 1u << i;
            critical_exit(f);
            void *p = &page_pool[i * PAGE_SIZE];
            memset(p, 0, PAGE_SIZE);
            return p;
        }
    }
    critical_exit(f);
    return NULL;
}

void page_free(void *p)
{
    uintptr_t off = (uintptr_t)p - (uintptr_t)page_pool;
    if ((uintptr_t)p < (uintptr_t)page_pool || off >= sizeof(page_pool) || (off & (PAGE_SIZE - 1))) return;

    uint32_t f = critical_enter();
    page_used_mask &= ~(1u << (off >> 12));
    critical_exit(f);
}

unsigned page_free_count(void)
{
    unsigned n = 0;
    uint32_t f = critical_enter();
    for (unsigned i = 0; i < CONFIG_PAGE_POOL_PAGES; i++)
        if (!(page_used_mask & (1u << i))) n++;
    critical_exit(f);
    return n;
}

/* ------------------------------------------------------------------ */
/* fixed-size object pool                                              */
/* ------------------------------------------------------------------ */
void pool_init(struct pool *p, void *mem, uint32_t obj_size, uint32_t count)
{
    obj_size = ALIGN_UP(obj_size, 4);
    if (obj_size < sizeof(void *)) obj_size = sizeof(void *);

    p->free_list = NULL;
    for (uint32_t i = count; i-- > 0;) {
        void **o = (void **)((uint8_t *)mem + i * obj_size);
        *o = p->free_list;
        p->free_list = o;
    }
    p->obj_size = obj_size;
    p->count = count;
    p->avail = count;
}

void *pool_alloc(struct pool *p)
{
    uint32_t f = critical_enter();
    void **o = (void **)p->free_list;
    if (o) {
        p->free_list = *o;
        p->avail--;
    }
    critical_exit(f);
    return o;
}

void pool_free(struct pool *p, void *obj)
{
    if (!obj) return;
    uint32_t f = critical_enter();
    *(void **)obj = p->free_list;
    p->free_list = obj;
    p->avail++;
    critical_exit(f);
}
