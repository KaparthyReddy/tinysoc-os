/* apps/demo_dma_iommu.c : the DMA API and the IOMMU doing their job.
 *   1. mapped copy works and the data arrives
 *   2. a device cannot write through a read-only (DMA_TO_DEVICE) mapping
 *   3. an unmapped device address faults instead of touching memory
 *   4. running off the end of a mapping hits the guard page, not the next buffer
 *   5. two threads sharing the one DMA channel through the driver's mutex
 * The demo prints each result and exits with the number of failures. */
#include <tsos/kernel.h>
#include <tsos/sched.h>
#include <tsos/mem.h>
#include <tsos/klog.h>
#include <tsos/klib.h>
#include <tsos/soc.h>
#include <tsos/dev/dma.h>
#include <tsos/dev/iommu.h>

static int failures;

#define CHECK(cond, ...) \
    do { if (cond) kprintf("  ok:   "); else { kprintf("  FAIL: "); failures++; } \
         kprintf(__VA_ARGS__); kprintf("\n"); } while (0)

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

/* ---- 5: concurrent users of the DMA channel ---- */
struct job { uint32_t seed; int ok; int copies; };

static void dma_job(void *arg)
{
    struct job *j = (struct job *)arg;
    uint32_t *src = (uint32_t *)kmalloc(128);
    uint32_t *dst = (uint32_t *)kmalloc(128);

    j->ok = (src && dst);
    for (int n = 0; j->ok && n < 8; n++) {
        fill(src, 32, j->seed + (uint32_t)n);
        memset(dst, 0, 128);
        dma_addr_t s = dma_map(src, 128, DMA_TO_DEVICE);
        dma_addr_t d = dma_map(dst, 128, DMA_FROM_DEVICE);
        int rc = (s && d) ? dma_memcpy(d, s, 128, TMO) : TS_ENOMEM;
        if (d) dma_unmap(d, 128);
        if (s) dma_unmap(s, 128);
        if (rc != TS_OK || !same(src, dst, 32)) j->ok = 0;
        else j->copies++;
        thread_yield();
    }
    kfree(src);
    kfree(dst);
}

void app_main(void *arg)
{
    (void)arg;
    struct iommu_stats is0, is1;
    struct dma_stats ds;
    int rc;

    kprintf("\nDMA + IOMMU demo\n");

    /* ---- 1: basic mapped copy ---- */
    kprintf("1. mapped copy\n");
    uint32_t *src = (uint32_t *)kmalloc(256);
    uint32_t *dst = (uint32_t *)kmalloc(256);
    CHECK(src && dst, "allocated two 256-byte buffers");
    if (!src || !dst) kernel_exit(1);
    fill(src, 64, 0xA0000000u);
    memset(dst, 0, 256);

    dma_addr_t s = dma_map(src, 256, DMA_TO_DEVICE);
    dma_addr_t d = dma_map(dst, 256, DMA_FROM_DEVICE);
    CHECK(s >= IOVA_BASE && d >= IOVA_BASE && s != d, "device addresses %p and %p", (void *)(uintptr_t)s, (void *)(uintptr_t)d);
    rc = dma_memcpy(d, s, 256, TMO);
    CHECK(rc == TS_OK, "dma_memcpy returned %s", ts_strerror(rc));
    CHECK(same(src, dst, 64), "destination holds the source data");

    /* ---- 2: write through a read-only mapping ---- */
    kprintf("2. permissions\n");
    uint32_t *ro = (uint32_t *)kmalloc(64);
    fill(ro, 16, 0x11110000u);
    uint32_t ro_copy[16];
    memcpy(ro_copy, ro, sizeof(ro_copy));
    dma_addr_t r = dma_map(ro, 64, DMA_TO_DEVICE);              /* read-only for the device */
    iommu_get_stats(&is0);
    rc = dma_memcpy(r, s, 64, TMO);                             /* ...so writing to it must fault */
    iommu_get_stats(&is1);
    CHECK(rc == TS_EFAULT, "write to a read-only mapping gives %s", ts_strerror(rc));
    CHECK(same(ro, ro_copy, 16), "the protected buffer is untouched");
    CHECK(is1.faults == is0.faults + 1 && is1.last_fault_type == IOMMU_FAULT_PERM_W,
          "IOMMU recorded one write-permission fault (type %u)", is1.last_fault_type);
    dma_unmap(r, 64);
    kfree(ro);

    /* ---- 3: unmapped device address ---- */
    kprintf("3. unmapped addresses\n");
    iommu_get_stats(&is0);
    rc = dma_memcpy(d, IOVA_BASE + 0x100000u, 64, TMO);
    iommu_get_stats(&is1);
    CHECK(rc == TS_EFAULT, "read from an unmapped address gives %s", ts_strerror(rc));
    CHECK(is1.faults == is0.faults + 1 && is1.last_fault_type == IOMMU_FAULT_INVALID,
          "IOMMU recorded an invalid-translation fault at 0x%x", is1.last_fault_addr);
    rc = dma_memcpy(d, 0x50000000u, 64, TMO);                   /* outside the 4 MiB window entirely */
    CHECK(rc == TS_EFAULT, "address outside the IOVA window gives %s", ts_strerror(rc));

    dma_unmap(d, 256);
    dma_unmap(s, 256);

    /* ---- 4: guard page ---- */
    kprintf("4. guard page\n");
    uint8_t *pg = (uint8_t *)page_alloc();                      /* one whole, page-aligned page */
    CHECK(pg != NULL, "got a spare page-table-pool page");
    if (pg) {
        dma_addr_t gs = dma_map(src, 256, DMA_TO_DEVICE);
        dma_addr_t gd = dma_map(pg, 4096, DMA_FROM_DEVICE);
        rc = dma_memcpy(gd, gs, 4096 + 64, TMO);                /* asks for more than the page holds */
        CHECK(rc == TS_EFAULT, "overrunning the mapping gives %s", ts_strerror(rc));
        dma_unmap(gd, 4096);
        dma_unmap(gs, 256);
        page_free(pg);
    }

    /* ---- 5: shared channel ---- */
    kprintf("5. two threads, one DMA channel\n");
    struct job j1 = { 0x1000u, 0, 0 }, j2 = { 0x2000u, 0, 0 };
    struct thread *t1 = thread_create("dma1", dma_job, &j1, PRIO_NORMAL, 1024, 0);
    struct thread *t2 = thread_create("dma2", dma_job, &j2, PRIO_NORMAL, 1024, 0);
    CHECK(t1 && t2, "created two worker threads");
    if (t1) thread_join(t1, NULL, TICKS_FOREVER);
    if (t2) thread_join(t2, NULL, TICKS_FOREVER);
    CHECK(j1.ok && j1.copies == 8, "thread 1: %d/8 verified copies", j1.copies);
    CHECK(j2.ok && j2.copies == 8, "thread 2: %d/8 verified copies", j2.copies);

    kfree(src);
    kfree(dst);

    dma_get_stats(&ds);
    iommu_get_stats(&is1);
    kprintf("dma: %u transfers, %u errors; iommu: %u faults, %u pages still mapped (expect 0)\n",
            ds.transfers, ds.errors, is1.faults, is1.mapped_pages);
    CHECK(is1.mapped_pages == 0, "every mapping was released");

    kprintf(failures ? "demo FAILED (%d)\n" : "demo PASSED\n", failures);
    kernel_exit((uint32_t)failures);
}
