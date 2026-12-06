/* drivers/dma.c : DMA engine driver and the map/unmap API.
 *
 * One transfer at a time (a mutex serialises callers, with priority inheritance). The caller
 * blocks on a completion that the DMA "done" or "error" interrupt signals. An IOMMU fault shows
 * up twice: as the IOMMU's own fault interrupt (statistics) and as a DMA error (the return value). */
#include <tsos/dev/dma.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/irq.h>
#include <tsos/soc.h>
#include <tsos/klib.h>

static struct mutex      dma_mtx;
static struct completion dma_done;
static volatile bool     dma_failed;
static volatile uint32_t dma_err_code;
static struct dma_stats  stats;

static void dma_done_isr(void *arg)
{
    (void)arg;
    if (DMA_STATUS & DMA_ST_DONE) {
        DMA_STATUS = DMA_ST_DONE;
        complete(&dma_done);
    }
}

static void dma_err_isr(void *arg)
{
    (void)arg;
    uint32_t s = DMA_STATUS;
    if (s & DMA_ST_ERROR) {
        dma_err_code = DMA_ST_ERR_CODE(s);
        dma_failed = true;
        DMA_STATUS = DMA_ST_ERROR;
        complete(&dma_done);
    }
}

void dma_init(void)
{
    mutex_init(&dma_mtx);
    completion_init(&dma_done);
    memset(&stats, 0, sizeof(stats));
    DMA_CTRL = 0;
    DMA_STATUS = DMA_ST_DONE | DMA_ST_ERROR;

    irq_register(IRQ_SRC_DMA_DONE, dma_done_isr, NULL);
    irq_register(IRQ_SRC_DMA_ERR, dma_err_isr, NULL);
    irq_enable(IRQ_SRC_DMA_DONE);
    irq_enable(IRQ_SRC_DMA_ERR);
}

dma_addr_t dma_map(void *buf, uint32_t len, enum dma_dir dir)
{
    if (!buf || !len) return 0;

    uint32_t pa     = (uint32_t)(uintptr_t)buf;
    uint32_t off    = pa & 0xFFFu;
    uint32_t npages = (off + len + 0xFFFu) >> 12;

    dma_addr_t iova = iova_alloc(npages);
    if (!iova) return 0;

    uint32_t prot = (dir == DMA_TO_DEVICE) ? IOMMU_PROT_R : (IOMMU_PROT_R | IOMMU_PROT_W);
    if (iommu_map(iova, pa & ~0xFFFu, npages, prot) != TS_OK) {
        iova_free(iova, npages);
        return 0;
    }
    stats.maps++;
    return iova + off;
}

void dma_unmap(dma_addr_t addr, uint32_t len)
{
    uint32_t off    = addr & 0xFFFu;
    uint32_t base   = addr & ~0xFFFu;
    uint32_t npages = (off + len + 0xFFFu) >> 12;

    iommu_unmap(base, npages);
    iova_free(base, npages);
    stats.unmaps++;
}

int dma_memcpy(dma_addr_t dst, dma_addr_t src, uint32_t len, tick_t timeout)
{
    if (!len || (len & 3u) || (src & 3u) || (dst & 3u)) return TS_EINVAL;

    int rc = mutex_lock(&dma_mtx, timeout);
    if (rc != TS_OK) return rc;

    completion_reinit(&dma_done);
    dma_failed = false;
    dma_err_code = 0;
    DMA_STATUS = DMA_ST_DONE | DMA_ST_ERROR;          /* clear leftovers */
    DMA_SRC = src;
    DMA_DST = dst;
    DMA_LEN = len;
    DMA_CTRL = DMA_CTRL_START | DMA_CTRL_IRQ_EN;

    rc = wait_for_completion(&dma_done, timeout);

    if (rc == TS_ETIMEDOUT) {
        DMA_CTRL = DMA_CTRL_ABORT | DMA_CTRL_IRQ_EN;  /* stops at the next word boundary */
        for (unsigned i = 0; i < 50 && (DMA_STATUS & DMA_ST_BUSY); i++) thread_sleep(1);
        DMA_STATUS = DMA_ST_DONE | DMA_ST_ERROR;
        stats.errors++;
    } else if (dma_failed) {
        stats.errors++;
        stats.last_error = dma_err_code;
        switch (dma_err_code) {
        case DMA_ERR_SRC_FAULT:
        case DMA_ERR_DST_FAULT: rc = TS_EFAULT; break;
        case DMA_ERR_BAD_LEN:   rc = TS_EINVAL; break;
        default:                rc = TS_EIO;    break;
        }
    } else {
        stats.transfers++;
        stats.bytes += len;
    }

    mutex_unlock(&dma_mtx);
    return rc;
}

void dma_get_stats(struct dma_stats *s)
{
    uint32_t f = critical_enter();
    *s = stats;
    critical_exit(f);
}
