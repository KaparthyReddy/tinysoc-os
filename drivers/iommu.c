/* drivers/iommu.c : Sv32 IOMMU driver.
 *
 * One 4 MiB IOVA window at IOVA_BASE is served by a single level-0 table. The allocator hands out
 * runs of pages from a bitmap and always keeps one extra UNMAPPED page after each allocation: a
 * guard page, so a device that runs past the end of its buffer takes a fault instead of silently
 * touching the next mapping. */
#include <tsos/dev/iommu.h>
#include <tsos/mem.h>
#include <tsos/irq.h>
#include <tsos/soc.h>
#include <tsos/sync.h>
#include <tsos/klib.h>
#include <tsos/kernel.h>

#define L1_INDEX  ((IOVA_BASE >> 22) & 0x3FFu)

static uint32_t *l1, *l0;
static uint32_t  bitmap[IOVA_PAGES / 32];
static struct iommu_stats stats;

static void fault_isr(void *arg)
{
    (void)arg;
    uint32_t s = IOMMU_STATUS;
    if (s & IOMMU_ST_FAULT_VALID) {
        stats.faults++;
        stats.last_fault_type = IOMMU_ST_FAULT_TYPE(s);
        stats.last_fault_addr = IOMMU_FAULT_ADDR;
        IOMMU_STATUS = IOMMU_ST_FAULT_VALID;          /* W1C: drops the level and re-arms the latch */
    }
}

void iommu_init(void)
{
    l1 = (uint32_t *)page_alloc();
    l0 = (uint32_t *)page_alloc();
    BUG_ON(!l1 || !l0);

    l1[L1_INDEX] = PTE_TABLE(l0);
    memset(bitmap, 0, sizeof(bitmap));
    memset(&stats, 0, sizeof(stats));

    IOMMU_PTBR   = (uint32_t)(uintptr_t)l1 >> 12;
    IOMMU_FLUSH  = 1u;
    IOMMU_STATUS = IOMMU_ST_FAULT_VALID;
    IOMMU_CTRL   = IOMMU_CTRL_ENABLE | IOMMU_CTRL_FAULT_IRQ_EN;

    irq_register(IRQ_SRC_IOMMU, fault_isr, NULL);
    irq_enable(IRQ_SRC_IOMMU);
}

void iommu_flush(void) { IOMMU_FLUSH = 1u; }

static bool window_ok(dma_addr_t iova, uint32_t npages)
{
    if ((iova & 0xFFFu) || npages == 0 || npages > IOVA_PAGES) return false;
    if (iova < IOVA_BASE) return false;
    return ((iova - IOVA_BASE) >> 12) + npages <= IOVA_PAGES;
}

int iommu_map(dma_addr_t iova, uint32_t pa, uint32_t npages, uint32_t prot)
{
    if (!window_ok(iova, npages) || (pa & 0xFFFu) || !(prot & (IOMMU_PROT_R | IOMMU_PROT_W))) return TS_EINVAL;

    uint32_t flags = PTE_R | ((prot & IOMMU_PROT_W) ? PTE_W : 0u);   /* W always comes with R */
    uint32_t idx = (iova >> 12) & 0x3FFu;

    uint32_t f = critical_enter();
    for (uint32_t i = 0; i < npages; i++) {
        if (!(l0[idx + i] & PTE_V)) stats.mapped_pages++;
        l0[idx + i] = PTE_LEAF(pa + (i << 12), flags);
    }
    IOMMU_FLUSH = 1u;
    critical_exit(f);
    return TS_OK;
}

int iommu_unmap(dma_addr_t iova, uint32_t npages)
{
    if (!window_ok(iova, npages)) return TS_EINVAL;

    uint32_t idx = (iova >> 12) & 0x3FFu;
    uint32_t f = critical_enter();
    for (uint32_t i = 0; i < npages; i++) {
        if (l0[idx + i] & PTE_V) stats.mapped_pages--;
        l0[idx + i] = 0;
    }
    IOMMU_FLUSH = 1u;                                 /* stale TLB entries must not outlive the mapping */
    critical_exit(f);
    return TS_OK;
}

/* ------------------------------------------------------------------ */
/* IOVA allocator                                                      */
/* ------------------------------------------------------------------ */
static bool bit_get(uint32_t i) { return (bitmap[i >> 5] & (1u << (i & 31u))) != 0; }
static void bit_set(uint32_t i) { bitmap[i >> 5] |= (1u << (i & 31u)); }
static void bit_clr(uint32_t i) { bitmap[i >> 5] &= ~(1u << (i & 31u)); }

dma_addr_t iova_alloc(uint32_t npages)
{
    uint32_t need = npages + 1;                       /* + guard page */
    if (npages == 0 || need > IOVA_PAGES) return 0;

    uint32_t f = critical_enter();
    uint32_t run = 0, start = 0;
    for (uint32_t i = 0; i < IOVA_PAGES; i++) {
        if ((i & 31u) == 0 && bitmap[i >> 5] == 0xFFFFFFFFu) {   /* whole word in use: skip it */
            run = 0;
            i += 31;
            continue;
        }
        if (bit_get(i)) { run = 0; continue; }
        if (run == 0) start = i;
        if (++run == need) {
            for (uint32_t j = start; j < start + need; j++) bit_set(j);
            critical_exit(f);
            return IOVA_BASE + (start << 12);
        }
    }
    critical_exit(f);
    return 0;
}

void iova_free(dma_addr_t iova, uint32_t npages)
{
    if (iova < IOVA_BASE) return;
    uint32_t start = (iova - IOVA_BASE) >> 12;
    uint32_t f = critical_enter();
    for (uint32_t j = start; j < start + npages + 1 && j < IOVA_PAGES; j++) bit_clr(j);
    critical_exit(f);
}

uint32_t iova_free_pages(void)
{
    uint32_t n = 0;
    uint32_t f = critical_enter();
    for (uint32_t i = 0; i < IOVA_PAGES; i++)
        if (!bit_get(i)) n++;
    critical_exit(f);
    return n;
}

void iommu_get_stats(struct iommu_stats *s)
{
    uint32_t f = critical_enter();
    *s = stats;
    critical_exit(f);
    s->tlb_hits   = IOMMU_TLB_HITS;
    s->tlb_misses = IOMMU_TLB_MISSES;
}
