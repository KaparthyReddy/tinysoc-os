/* include/tsos/soc.h : tinysoc-bringup register map (see that repo's docs/memory-map.md) */
#ifndef TSOS_SOC_H
#define TSOS_SOC_H

#include <tsos/types.h>

#define BOOTROM_BASE    0x00000000u
#define UART_BASE       0x10000000u
#define CLINT_BASE      0x10001000u
#define INTC_BASE       0x10002000u
#define DMA_BASE        0x10003000u
#define IOMMU_BASE      0x10004000u
#define SYSCTRL_BASE    0x10005000u
#define SRAM_BASE       0x20000000u
#define SRAM_SIZE       0x00010000u

#define REG32(addr)     (*(volatile uint32_t *)(addr))

/* UART */
#define UART_TXDATA     REG32(UART_BASE + 0x00u)
#define UART_RXDATA     REG32(UART_BASE + 0x04u)
#define UART_STATUS     REG32(UART_BASE + 0x08u)
#define UART_CTRL       REG32(UART_BASE + 0x0Cu)
#define UART_BAUD_DIV   REG32(UART_BASE + 0x10u)
#define UART_ST_TX_READY    BIT(0)
#define UART_ST_RX_VALID    BIT(1)
#define UART_ST_RX_OVERRUN  BIT(2)     /* W1C */
#define UART_CTRL_RX_IRQ_EN BIT(0)
#define UART_CTRL_TX_IRQ_EN BIT(1)
#define UART_CTRL_LOOPBACK  BIT(2)

/* CLINT */
#define CLINT_MSIP          REG32(CLINT_BASE + 0x00u)
#define CLINT_MTIMECMP_LO   REG32(CLINT_BASE + 0x04u)
#define CLINT_MTIMECMP_HI   REG32(CLINT_BASE + 0x08u)
#define CLINT_MTIME_LO      REG32(CLINT_BASE + 0x0Cu)
#define CLINT_MTIME_HI      REG32(CLINT_BASE + 0x10u)

/* INTC */
#define INTC_PENDING        REG32(INTC_BASE + 0x00u)
#define INTC_ENABLE         REG32(INTC_BASE + 0x04u)
#define INTC_CLAIM          REG32(INTC_BASE + 0x08u)    /* read: claim, write: complete */
#define INTC_INSERVICE      REG32(INTC_BASE + 0x0Cu)
#define IRQ_SRC_UART        1u
#define IRQ_SRC_DMA_DONE    2u
#define IRQ_SRC_DMA_ERR     3u
#define IRQ_SRC_IOMMU       4u
#define IRQ_NUM_SRC         8u

/* DMA */
#define DMA_CTRL            REG32(DMA_BASE + 0x00u)
#define DMA_STATUS          REG32(DMA_BASE + 0x04u)
#define DMA_SRC             REG32(DMA_BASE + 0x08u)
#define DMA_DST             REG32(DMA_BASE + 0x0Cu)
#define DMA_LEN             REG32(DMA_BASE + 0x10u)
#define DMA_REMAIN          REG32(DMA_BASE + 0x14u)
#define DMA_CTRL_START      BIT(0)
#define DMA_CTRL_IRQ_EN     BIT(1)
#define DMA_CTRL_SRC_FIXED  BIT(2)
#define DMA_CTRL_DST_FIXED  BIT(3)
#define DMA_CTRL_ABORT      BIT(4)
#define DMA_ST_BUSY         BIT(0)
#define DMA_ST_DONE         BIT(1)     /* W1C */
#define DMA_ST_ERROR        BIT(2)     /* W1C */
#define DMA_ST_ERR_CODE(s)  (((s) >> 8) & 0xFu)
#define DMA_ERR_NONE        0u
#define DMA_ERR_SRC_FAULT   1u
#define DMA_ERR_DST_FAULT   2u
#define DMA_ERR_BUS         3u
#define DMA_ERR_BAD_LEN     4u

/* IOMMU */
#define IOMMU_CTRL          REG32(IOMMU_BASE + 0x00u)
#define IOMMU_PTBR          REG32(IOMMU_BASE + 0x04u)
#define IOMMU_FLUSH         REG32(IOMMU_BASE + 0x08u)
#define IOMMU_STATUS        REG32(IOMMU_BASE + 0x0Cu)
#define IOMMU_FAULT_ADDR    REG32(IOMMU_BASE + 0x10u)
#define IOMMU_TLB_HITS      REG32(IOMMU_BASE + 0x14u)
#define IOMMU_TLB_MISSES    REG32(IOMMU_BASE + 0x18u)
#define IOMMU_CTRL_ENABLE       BIT(0)
#define IOMMU_CTRL_FAULT_IRQ_EN BIT(1)
#define IOMMU_ST_FAULT_VALID    BIT(0)     /* W1C */
#define IOMMU_ST_FAULT_TYPE(s)  (((s) >> 1) & 0x7u)
#define IOMMU_FAULT_INVALID     1u
#define IOMMU_FAULT_PERM_R      2u
#define IOMMU_FAULT_PERM_W      3u
#define IOMMU_FAULT_RESERVED    4u
#define IOMMU_FAULT_PTW_BUS     5u

#define PTE_V   BIT(0)
#define PTE_R   BIT(1)
#define PTE_W   BIT(2)
#define PTE_X   BIT(3)
#define PTE_TABLE(pa)        ((((uint32_t)(pa)) >> 12 << 10) | PTE_V)
#define PTE_LEAF(pa, flags)  ((((uint32_t)(pa)) >> 12 << 10) | PTE_V | (flags))

/* SYSCTRL */
#define SYS_CHIP_ID         REG32(SYSCTRL_BASE + 0x00u)
#define SYS_BOOT_MODE       REG32(SYSCTRL_BASE + 0x08u)
#define SYS_SCRATCH         REG32(SYSCTRL_BASE + 0x0Cu)
#define SYS_TEST_RESULT     REG32(SYSCTRL_BASE + 0x10u)    /* 1 = PASS, else FAIL code << 1 */
#define SYS_CLK_HZ          REG32(SYSCTRL_BASE + 0x18u)
#define SOC_CHIP_ID_VALUE   0x715C0001u

#endif /* TSOS_SOC_H */
