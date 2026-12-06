/* include/tsos/config.h : compile-time configuration */
#ifndef TSOS_CONFIG_H
#define TSOS_CONFIG_H

#ifndef CONFIG_TICK_HZ
#define CONFIG_TICK_HZ          100      /* scheduler tick; sim CPU is slow, keep this low */
#endif
#define CONFIG_SLICE_TICKS      2        /* round-robin time slice */
#define CONFIG_PRIO_LEVELS      8        /* 0 = idle ... 7 = highest */
#define CONFIG_MAX_THREADS      16
#define CONFIG_DEFAULT_STACK    1024     /* bytes */
#define CONFIG_IRQ_STACK        1024     /* must match arch/riscv/link.ld */
#define CONFIG_HEAP_SIZE        (12 * 1024)
#define CONFIG_PAGE_POOL_PAGES  3        /* 4 KiB pages for IOMMU page tables (2 used by the driver) */
#define CONFIG_TRACE_ENTRIES    64       /* power of two */
#define CONFIG_UART_RX_BUF      64       /* power of two */
#define CONFIG_UART_TX_BUF      128      /* power of two */
#define CONFIG_KLOG_LINE        128

#ifndef CONFIG_UART_TX_IRQ
#define CONFIG_UART_TX_IRQ      1        /* interrupt-driven TX; tests can build with 0 for speed */
#endif
#ifndef CONFIG_LOGLEVEL
#define CONFIG_LOGLEVEL         3        /* 0 err, 1 warn, 2 info, 3 debug */
#endif

#define CONFIG_STACK_CANARY     0xDEADC0DEu
#define CONFIG_STACK_FILL       0xA5A5A5A5u

#endif /* TSOS_CONFIG_H */
