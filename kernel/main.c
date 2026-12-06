/* kernel/main.c : boot sequence. entry.S jumps here on the IRQ stack with interrupts off. */
#include <tsos/kernel.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/mem.h>
#include <tsos/irq.h>
#include <tsos/timer.h>
#include <tsos/work.h>
#include <tsos/trace.h>
#include <tsos/klog.h>
#include <tsos/soc.h>
#include <tsos/dev/uart.h>
#include <tsos/dev/dma.h>
#include <tsos/dev/iommu.h>
#include "internal.h"

static void idle_thread(void *arg)
{
    (void)arg;
    for (;;) {
        thread_reap_detached();
        arch_wfi();
    }
}

static void main_thread(void *arg)
{
    app_main(arg);
    thread_exit(0);
}

void kernel_main(void)
{
    uart_init();                                    /* polled: lets early boot print */
    heap_init();
    trace_clear();
    sched_init();
    intc_init();
    clint_init();
    iommu_init();
    dma_init();
    workqueue_init();

    BUG_ON(!thread_create("idle", idle_thread, NULL, PRIO_IDLE, 512, 0));
    BUG_ON(!thread_create("main", main_thread, NULL, PRIO_NORMAL, 2048, 0));

    uart_enable_irqs(CONFIG_UART_TX_IRQ != 0);

    kprintf("\ntinysoc-os: chip %08x, clk %u Hz, tick %u Hz\n",
            SYS_CHIP_ID, SYS_CLK_HZ, (uint32_t)CONFIG_TICK_HZ);
    pr_info("boot complete, starting scheduler");

    sched_start();
}
