/* include/tsos/dev/dma.h : DMA API in the style of Linux dma_map_single()/dma_unmap_single() */
#ifndef TSOS_DEV_DMA_H
#define TSOS_DEV_DMA_H

#include <tsos/types.h>
#include <tsos/dev/iommu.h>

enum dma_dir {
    DMA_TO_DEVICE,          /* the device only reads the buffer  -> mapped read-only */
    DMA_FROM_DEVICE,        /* the device writes the buffer      -> mapped read/write */
    DMA_BIDIRECTIONAL
};

struct dma_stats {
    uint32_t transfers, errors, bytes;
    uint32_t last_error;    /* DMA engine error code of the last failure */
    uint32_t maps, unmaps;
};

void dma_init(void);

/* Map [buf, buf+len) for the device. The whole pages are made accessible (IOMMU granularity).
 * Returns the device address, or 0 on failure (no IOVA space or no page-table memory). */
dma_addr_t dma_map(void *buf, uint32_t len, enum dma_dir dir);
void       dma_unmap(dma_addr_t addr, uint32_t len);

/* Blocking copy between two mapped device addresses. len must be a non-zero multiple of 4 and
 * both addresses word aligned. Returns TS_OK, TS_ETIMEDOUT, TS_EFAULT (IOMMU fault: unmapped
 * address or permission), TS_EIO (bus error), TS_EINVAL (bad length/alignment). */
int dma_memcpy(dma_addr_t dst, dma_addr_t src, uint32_t len, tick_t timeout);

void dma_get_stats(struct dma_stats *s);

#endif /* TSOS_DEV_DMA_H */
