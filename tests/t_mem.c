/* tests/t_mem.c : heap, page pool, object pool */
#include "ktest.h"

KTEST(heap_basic)
{
    struct heap_stats a, b;
    heap_get_stats(&a);

    void *p1 = kmalloc(1), *p2 = kmalloc(100), *p3 = kmalloc(8);
    KASSERT(p1 && p2 && p3);
    KASSERT_EQ(((uint32_t)(uintptr_t)p1 | (uint32_t)(uintptr_t)p2 | (uint32_t)(uintptr_t)p3) & 7u, 0u);
    memset(p2, 0xAB, 100);

    heap_get_stats(&b);
    KASSERT_EQ(b.used, a.used + 8 + 104 + 8);      /* sizes are rounded up to 8 */
    KASSERT_EQ(heap_check(), 0);

    kfree(p2);
    kfree(p1);
    kfree(p3);
    heap_get_stats(&b);
    KASSERT_EQ(b.used, a.used);
    KASSERT_EQ(b.free_blocks, a.free_blocks);      /* everything coalesced again */
    KASSERT_EQ(heap_check(), 0);
    kfree(NULL);                                   /* harmless */
    return 0;
}

KTEST(heap_coalescing)
{
    struct heap_stats h0, h1;
    heap_get_stats(&h0);

    void *a = kmalloc(64), *b = kmalloc(64), *c = kmalloc(64), *d = kmalloc(64);
    KASSERT(a && b && c && d);
    heap_get_stats(&h1);
    uint32_t blocks_with_all = h1.free_blocks;

    kfree(b);
    kfree(c);                                      /* b and c are neighbours: one merged hole */
    heap_get_stats(&h1);
    KASSERT_EQ(h1.free_blocks, blocks_with_all + 1);

    void *e = kmalloc(130);                        /* too big for 64, fits the merged hole (136) */
    KASSERT(e == b);                               /* first fit lands in the hole */
    kfree(e);
    kfree(a);                                      /* merges forward into the hole */
    kfree(d);                                      /* merges backward AND forward */
    heap_get_stats(&h1);
    KASSERT_EQ(h1.used, h0.used);
    KASSERT_EQ(h1.free_blocks, h0.free_blocks);
    KASSERT_EQ(heap_check(), 0);
    return 0;
}

KTEST(heap_exhaustion_and_recovery)
{
    enum { N = 64 };
    void *p[N];
    unsigned n = 0;
    struct heap_stats h0, h1;
    heap_get_stats(&h0);

    while (n < N) {
        p[n] = kmalloc(256);
        if (!p[n]) break;
        n++;
    }
    KASSERT(n > 8 && n < N);                       /* the heap ran dry */
    KASSERT(kmalloc(256) == NULL);
    KASSERT_EQ(heap_check(), 0);

    for (unsigned i = 0; i < n; i += 2) kfree(p[i]);   /* free every other block, then the rest */
    KASSERT_EQ(heap_check(), 0);
    for (unsigned i = 1; i < n; i += 2) kfree(p[i]);

    heap_get_stats(&h1);
    KASSERT_EQ(h1.used, h0.used);
    KASSERT_EQ(h1.free_blocks, h0.free_blocks);
    void *again = kmalloc(256);
    KASSERT(again != NULL);
    kfree(again);
    return 0;
}

struct blk { uint8_t *p; uint32_t size; uint8_t seed; };

KTEST(heap_random_stress)
{
    static struct blk blks[24];
    struct heap_stats h0, h1;
    uint32_t x = 12345;
    heap_get_stats(&h0);
    memset(blks, 0, sizeof(blks));

    for (int iter = 0; iter < 400; iter++) {
        x = x * 1664525u + 1013904223u;
        struct blk *b = &blks[(x >> 8) % 24];
        if (b->p) {
            for (uint32_t j = 0; j < b->size; j++)
                KASSERT_EQ(b->p[j], (uint8_t)(b->seed + j));   /* nobody scribbled over it */
            kfree(b->p);
            b->p = NULL;
        } else {
            b->size = 8 + ((x >> 16) % 200);
            b->seed = (uint8_t)(x >> 4);
            b->p = (uint8_t *)kmalloc(b->size);
            if (b->p)
                for (uint32_t j = 0; j < b->size; j++) b->p[j] = (uint8_t)(b->seed + j);
        }
        if ((iter & 63) == 0) KASSERT_EQ(heap_check(), 0);
    }
    for (int i = 0; i < 24; i++) kfree(blks[i].p);

    heap_get_stats(&h1);
    KASSERT_EQ(h1.used, h0.used);
    KASSERT_EQ(heap_check(), 0);
    return 0;
}

KTEST(kzalloc_returns_zeroes)
{
    uint8_t *d = (uint8_t *)kmalloc(128);
    KASSERT(d != NULL);
    memset(d, 0xFF, 128);
    kfree(d);

    uint8_t *z = (uint8_t *)kzalloc(128);          /* likely the same block, now dirty */
    KASSERT(z != NULL);
    for (int i = 0; i < 128; i++) KASSERT_EQ(z[i], 0u);
    kfree(z);
    return 0;
}

static void heap_worker(void *arg)
{
    uint32_t id = (uint32_t)(uintptr_t)arg;
    uint32_t seed = id * 7919u;
    for (int i = 0; i < 60; i++) {
        seed = seed * 1103515245u + 12345u;
        uint32_t size = 8 + ((seed >> 8) % 120);
        uint8_t *p = (uint8_t *)kmalloc(size);
        if (!p) continue;
        memset(p, (int)id, size);
        thread_yield();                            /* the other worker allocates meanwhile */
        for (uint32_t j = 0; j < size; j++)
            if (p[j] != (uint8_t)id) panic("heap block of worker %u was overwritten", id);
        kfree(p);
    }
}

KTEST(heap_is_thread_safe)
{
    struct thread *t[2];
    for (int i = 0; i < 2; i++) {
        t[i] = thread_create("heapw", heap_worker, (void *)(uintptr_t)(i + 1), PRIO_NORMAL, 1024, 0);
        KASSERT(t[i] != NULL);
    }
    for (int i = 0; i < 2; i++) KASSERT_EQ(thread_join(t[i], NULL, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(heap_check(), 0);
    return 0;
}

KTEST(page_pool)
{
    unsigned free0 = page_free_count();
    void *pg[CONFIG_PAGE_POOL_PAGES];
    unsigned n = 0;

    KASSERT(free0 >= 1);
    while (n < free0) {
        pg[n] = page_alloc();
        KASSERT(pg[n] != NULL);
        KASSERT_EQ((uint32_t)(uintptr_t)pg[n] & 0xFFFu, 0u);   /* 4 KiB aligned */
        for (uint32_t i = 0; i < PAGE_SIZE / 4; i++) KASSERT_EQ(((uint32_t *)pg[n])[i], 0u);
        memset(pg[n], 0xFF, PAGE_SIZE);
        n++;
    }
    KASSERT(page_alloc() == NULL);
    KASSERT_EQ(page_free_count(), 0u);
    for (unsigned i = 0; i < n; i++) page_free(pg[i]);
    KASSERT_EQ(page_free_count(), free0);

    uint32_t *again = (uint32_t *)page_alloc();    /* zeroed again although it was dirtied */
    KASSERT(again != NULL);
    for (uint32_t i = 0; i < PAGE_SIZE / 4; i++) KASSERT_EQ(again[i], 0u);
    page_free(again);
    page_free((void *)0x12345);                    /* bogus pointers are ignored */
    KASSERT_EQ(page_free_count(), free0);
    return 0;
}

KTEST(object_pool)
{
    static uint32_t objs[8][4];
    struct pool p;
    void *o[8];

    pool_init(&p, objs, 16, 8);
    KASSERT_EQ(p.avail, 8u);
    for (int i = 0; i < 8; i++) {
        o[i] = pool_alloc(&p);
        KASSERT(o[i] != NULL);
        for (int j = 0; j < i; j++) KASSERT(o[j] != o[i]);
    }
    KASSERT(pool_alloc(&p) == NULL);
    KASSERT_EQ(p.avail, 0u);

    pool_free(&p, o[3]);
    KASSERT(pool_alloc(&p) == o[3]);               /* LIFO reuse */
    for (int i = 0; i < 8; i++) pool_free(&p, o[i]);
    KASSERT_EQ(p.avail, 8u);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(heap_basic), KCASE(heap_coalescing), KCASE(heap_exhaustion_and_recovery),
    KCASE(heap_random_stress), KCASE(kzalloc_returns_zeroes), KCASE(heap_is_thread_safe),
    KCASE(page_pool), KCASE(object_pool),
};
KTEST_MAIN(cases)
