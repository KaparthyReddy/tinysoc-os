/* tests/t_dma.c : DMA API + IOMMU driver: mapping, copies, faults, guard pages, concurrency */
#include "ktest.h"
#include <tsos/dev/dma.h>
#include <tsos/dev/iommu.h>

#define TMO  ms_to_ticks(2000)

static void fill(uint32_t *p, uint32_t words, uint32_t seed)
{
    for (uint32_t i = 0; i < words; i++) p[i] = seed + i * 0x01010101u;
}

static bool same(const uint32_t *a, const uint32_t *b, uint32_t words)
{
    for (uint32_t i = 0; i < words; i++)
        if (a[i] != b[i]) return false;
    return true;
}

static uint32_t pages_for(const void *buf, uint32_t len)
{
    return (((uint32_t)(uintptr_t)buf & 0xFFFu) + len + 0xFFFu) >> 12;
}

KTEST(map_unmap_accounting)
{
    struct iommu_stats s0, s1;
    uint8_t *buf = (uint8_t *)kmalloc(100);
    KASSERT(buf != NULL);

    uint32_t free0 = iova_free_pages();
    iommu_get_stats(&s0);
    uint32_t np = pages_for(buf, 100);

    dma_addr_t a = dma_map(buf, 100, DMA_BIDIRECTIONAL);
    KASSERT(a >= IOVA_BASE && a < IOVA_BASE + (IOVA_PAGES << 12));
    KASSERT_EQ(a & 0xFFFu, (uint32_t)(uintptr_t)buf & 0xFFFu);  /* offset inside the page is preserved */
    KASSERT_EQ(free0 - iova_free_pages(), np + 1);              /* the pages plus one guard page */
    iommu_get_stats(&s1);
    KASSERT_EQ(s1.mapped_pages, s0.mapped_pages + np);

    dma_unmap(a, 100);
    KASSERT_EQ(iova_free_pages(), free0);
    iommu_get_stats(&s1);
    KASSERT_EQ(s1.mapped_pages, s0.mapped_pages);
    kfree(buf);

    KASSERT(dma_map(NULL, 16, DMA_TO_DEVICE) == 0);
    KASSERT(dma_map(buf, 0, DMA_TO_DEVICE) == 0);
    return 0;
}

static int copy_once(uint32_t len, uint32_t seed)
{
    uint32_t *src = (uint32_t *)kmalloc(len), *dst = (uint32_t *)kmalloc(len);
    int rc = TS_ENOMEM;

    if (src && dst) {
        fill(src, len / 4, seed);
        memset(dst, 0xEE, len);
        dma_addr_t s = dma_map(src, len, DMA_TO_DEVICE);
        dma_addr_t d = dma_map(dst, len, DMA_FROM_DEVICE);
        rc = (s && d) ? dma_memcpy(d, s, len, TMO) : TS_ENOMEM;
        if (d) dma_unmap(d, len);
        if (s) dma_unmap(s, len);
        if (rc == TS_OK && !same(src, dst, len / 4)) rc = TS_EIO;
    }
    kfree(src);
    kfree(dst);
    return rc;
}

KTEST(copies_are_verified)
{
    static const uint32_t sizes[] = { 4, 64, 1000, 2048 };
    for (unsigned i = 0; i < ARRAY_SIZE(sizes); i++)
        KASSERT_EQ(copy_once(sizes[i], 0x1000u * (i + 1)), TS_OK);
    return 0;
}

KTEST(bad_parameters)
{
    uint32_t *buf = (uint32_t *)kmalloc(128);
    KASSERT(buf != NULL);
    dma_addr_t a = dma_map(buf, 128, DMA_BIDIRECTIONAL);
    KASSERT(a != 0);

    KASSERT_EQ(dma_memcpy(a, a + 64, 0, TMO), TS_EINVAL);       /* zero length */
    KASSERT_EQ(dma_memcpy(a, a + 64, 6, TMO), TS_EINVAL);       /* not a multiple of 4 */
    KASSERT_EQ(dma_memcpy(a + 2, a + 64, 8, TMO), TS_EINVAL);   /* misaligned destination */
    KASSERT_EQ(dma_memcpy(a, a + 65, 8, TMO), TS_EINVAL);       /* misaligned source */

    dma_unmap(a, 128);
    kfree(buf);
    return 0;
}

KTEST(write_to_read_only_mapping_faults)
{
    struct iommu_stats s0, s1;
    uint32_t *src = (uint32_t *)kmalloc(64), *ro = (uint32_t *)kmalloc(64), *out = (uint32_t *)kmalloc(64);
    uint32_t keep[16];
    KASSERT(src && ro && out);

    fill(src, 16, 0xA0u);
    fill(ro, 16, 0xB0u);
    memcpy(keep, ro, sizeof(keep));
    dma_addr_t s = dma_map(src, 64, DMA_TO_DEVICE);
    dma_addr_t r = dma_map(ro, 64, DMA_TO_DEVICE);              /* read-only for the device */
    dma_addr_t o = dma_map(out, 64, DMA_FROM_DEVICE);           /* writable */

    iommu_get_stats(&s0);
    KASSERT_EQ(dma_memcpy(r, s, 64, TMO), TS_EFAULT);           /* writing into a read-only mapping */
    iommu_get_stats(&s1);
    KASSERT(same(ro, keep, 16));                                /* memory untouched */
    KASSERT_EQ(s1.faults, s0.faults + 1);
    KASSERT_EQ(s1.last_fault_type, IOMMU_FAULT_PERM_W);

    memset(out, 0, 64);
    KASSERT_EQ(dma_memcpy(o, r, 64, TMO), TS_OK);               /* reading it is fine */
    KASSERT(same(out, keep, 16));

    dma_unmap(o, 64);
    dma_unmap(r, 64);
    dma_unmap(s, 64);
    kfree(src);
    kfree(ro);
    kfree(out);
    return 0;
}

KTEST(unmapped_addresses_fault)
{
    struct iommu_stats s0, s1;
    uint32_t *buf = (uint32_t *)kmalloc(64);
    KASSERT(buf != NULL);
    dma_addr_t a = dma_map(buf, 64, DMA_BIDIRECTIONAL);

    iommu_get_stats(&s0);
    KASSERT_EQ(dma_memcpy(a, IOVA_BASE + 0x200000u, 64, TMO), TS_EFAULT);   /* inside the window, never mapped */
    iommu_get_stats(&s1);
    KASSERT_EQ(s1.faults, s0.faults + 1);
    KASSERT_EQ(s1.last_fault_type, IOMMU_FAULT_INVALID);
    KASSERT_EQ(s1.last_fault_addr, IOVA_BASE + 0x200000u);

    KASSERT_EQ(dma_memcpy(a, 0x50000000u, 64, TMO), TS_EFAULT);             /* outside the window */
    KASSERT_EQ(dma_memcpy(a, 0x20000000u, 64, TMO), TS_EFAULT);             /* a raw physical address is not valid either */

    dma_unmap(a, 64);
    kfree(buf);
    return 0;
}

KTEST(use_after_unmap_faults)
{
    uint32_t *src = (uint32_t *)kmalloc(64), *dst = (uint32_t *)kmalloc(64);
    KASSERT(src && dst);
    fill(src, 16, 0x77u);
    dma_addr_t s = dma_map(src, 64, DMA_TO_DEVICE);
    dma_addr_t d = dma_map(dst, 64, DMA_FROM_DEVICE);

    KASSERT_EQ(dma_memcpy(d, s, 64, TMO), TS_OK);               /* warms the TLB */
    dma_unmap(d, 64);                                           /* must flush it */
    memset(dst, 0, 64);
    KASSERT_EQ(dma_memcpy(d, s, 64, TMO), TS_EFAULT);           /* a stale mapping would let this through */
    for (int i = 0; i < 16; i++) KASSERT_EQ(dst[i], 0u);

    dma_unmap(s, 64);
    kfree(src);
    kfree(dst);
    return 0;
}

KTEST(guard_page_stops_overruns)
{
    uint8_t *pg = (uint8_t *)page_alloc();
    uint32_t *src = (uint32_t *)kmalloc(64);
    KASSERT(pg && src);
    dma_addr_t d = dma_map(pg, 4096, DMA_FROM_DEVICE);
    dma_addr_t s = dma_map(src, 64, DMA_TO_DEVICE);

    KASSERT_EQ(dma_memcpy(d, s, 64, TMO), TS_OK);               /* inside the mapping */
    KASSERT_EQ(dma_memcpy(s, d, 4096 + 64, TMO), TS_EFAULT);    /* source runs into the unmapped neighbour */

    dma_unmap(d, 4096);
    dma_unmap(s, 64);
    page_free(pg);
    kfree(src);
    return 0;
}

KTEST(iova_space_exhaustion)
{
    static dma_addr_t maps[IOVA_PAGES / 2 + 4];
    uint8_t *pg = (uint8_t *)page_alloc();              /* page aligned: every mapping is exactly 1 page + guard */
    KASSERT(pg != NULL);

    unsigned n = 0;
    while (n < ARRAY_SIZE(maps)) {
        dma_addr_t a = dma_map(pg, 16, DMA_TO_DEVICE);
        if (!a) break;
        maps[n++] = a;
    }
    KASSERT_EQ(n, IOVA_PAGES / 2);
    KASSERT_EQ(iova_free_pages(), 0u);
    KASSERT(dma_map(pg, 16, DMA_TO_DEVICE) == 0);

    for (unsigned i = 0; i < n; i++) dma_unmap(maps[i], 16);
    KASSERT_EQ(iova_free_pages(), IOVA_PAGES);
    page_free(pg);
    return 0;
}

static void dma_worker(void *arg)
{
    volatile int *result = (volatile int *)arg;
    *result = 1;
    for (uint32_t n = 0; n < 6; n++) {
        int rc = copy_once(256, 0x5000u + n);
        if (rc != TS_OK) *result = 0;
        thread_yield();
    }
}

KTEST(three_threads_share_the_channel)
{
    static volatile int ok[3];
    static const uint8_t prios[3] = { PRIO_LOW, PRIO_NORMAL, PRIO_HIGH };
    struct thread *t[3];

    for (int i = 0; i < 3; i++) {
        ok[i] = -1;
        t[i] = thread_create("dmaw", dma_worker, (void *)&ok[i], prios[i], 1024, 0);
        KASSERT(t[i] != NULL);
    }
    for (int i = 0; i < 3; i++) KASSERT_EQ(thread_join(t[i], NULL, TICKS_FOREVER), TS_OK);
    for (int i = 0; i < 3; i++) KASSERT_EQ(ok[i], 1);
    return 0;
}

KTEST(timeout_aborts_and_engine_recovers)
{
    struct dma_stats d0, d1;
    uint32_t *src = (uint32_t *)kmalloc(2048), *dst = (uint32_t *)kmalloc(2048);
    KASSERT(src && dst);
    fill(src, 512, 0x4242u);
    dma_addr_t s = dma_map(src, 2048, DMA_TO_DEVICE);
    dma_addr_t d = dma_map(dst, 2048, DMA_FROM_DEVICE);

    dma_get_stats(&d0);
    KASSERT_EQ(dma_memcpy(d, s, 2048, NO_WAIT), TS_ETIMEDOUT);  /* no time to finish: aborted */
    dma_get_stats(&d1);
    KASSERT_EQ(d1.errors, d0.errors + 1);

    memset(dst, 0, 2048);
    KASSERT_EQ(dma_memcpy(d, s, 64, TMO), TS_OK);               /* the engine is usable again */
    KASSERT(same(src, dst, 16));

    dma_unmap(d, 2048);
    dma_unmap(s, 2048);
    kfree(src);
    kfree(dst);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(map_unmap_accounting), KCASE(copies_are_verified), KCASE(bad_parameters),
    KCASE(write_to_read_only_mapping_faults), KCASE(unmapped_addresses_fault),
    KCASE(use_after_unmap_faults), KCASE(guard_page_stops_overruns), KCASE(iova_space_exhaustion),
    KCASE(three_threads_share_the_channel), KCASE(timeout_aborts_and_engine_recovers),
};
KTEST_MAIN(cases)
