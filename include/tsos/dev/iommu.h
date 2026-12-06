/* include/tsos/dev/iommu.h : Sv32 IOMMU driver, IOVA allocator, page-table management */
#ifndef TSOS_DEV_IOMMU_H
#define TSOS_DEV_IOMMU_H

#include <tsos/types.h>

typedef uint32_t dma_addr_t;

/* The driver manages one 4 MiB IOVA window: a single level-1 slot pointing at one level-0 table. */
#define IOVA_BASE    0x40000000u
#define IOVA_PAGES   1024u

#define IOMMU_PROT_R   1u
#define IOMMU_PROT_W   2u      /* write permission always implies read (RISC-V PTEs cannot be write-only) */

struct iommu_stats {
    uint32_t faults;           /* fault interrupts handled */
    uint32_t last_fault_type;
    uint32_t last_fault_addr;
    uint32_t tlb_hits, tlb_misses;
    uint32_t mapped_pages;
};

void iommu_init(void);
int  iommu_map(dma_addr_t iova, uint32_t pa, uint32_t npages, uint32_t prot);
int  iommu_unmap(dma_addr_t iova, uint32_t npages);
void iommu_flush(void);
dma_addr_t iova_alloc(uint32_t npages);              /* 0 on failure */
void       iova_free(dma_addr_t iova, uint32_t npages);
uint32_t   iova_free_pages(void);
void iommu_get_stats(struct iommu_stats *s);

#endif /* TSOS_DEV_IOMMU_H */
