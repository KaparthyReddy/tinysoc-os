/* apps/shell.c : a small UART shell. Commands: help ps mem irq uptime trace sleep echo spawn
 * dma iommu uart panic exit. The prompt is "tsh> "; the testbench waits for it (expect/send). */
#include <tsos/kernel.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/mem.h>
#include <tsos/irq.h>
#include <tsos/trace.h>
#include <tsos/klog.h>
#include <tsos/klib.h>
#include <tsos/soc.h>
#include <tsos/dev/uart.h>
#include <tsos/dev/dma.h>
#include <tsos/dev/iommu.h>
#include "shell.h"

#define LINE_MAX  80
#define ARGV_MAX  6

typedef int (*cmd_fn)(int argc, char **argv);
struct cmd { const char *name; const char *help; cmd_fn fn; };

/* ---------------- commands ---------------- */
static int cmd_help(int argc, char **argv);

static void ps_one(struct thread *t, void *arg)
{
    (void)arg;
    kprintf("%2u %-8s %u/%u  %-8s %6u %6u %5u\n", (uint32_t)t->id, t->name,
            (uint32_t)t->base_prio, (uint32_t)t->prio, thread_state_name(t->state),
            t->run_ticks, t->switches, thread_stack_unused(t));
}

static int cmd_ps(int argc, char **argv)
{
    (void)argc; (void)argv;
    kprintf("ID NAME     PRIO  STATE     TICKS SWITCH  FREE\n");
    thread_foreach(ps_one, NULL);
    return 0;
}

static int cmd_mem(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct heap_stats h;
    heap_get_stats(&h);
    kprintf("heap: %u total, %u used, %u free, largest free %u, %u/%u blocks used/free, check=%d\n",
            h.total, h.used, h.free, h.largest_free, h.used_blocks, h.free_blocks, heap_check());
    kprintf("pages: %u free   iova pages free: %u\n", page_free_count(), iova_free_pages());
    return 0;
}

static int cmd_irq(int argc, char **argv)
{
    (void)argc; (void)argv;
    for (unsigned s = 1; s < IRQ_NUM_SRC; s++)
        if (irq_count(s)) kprintf("irq %u: %u\n", s, irq_count(s));
    kprintf("spurious: %u\n", irq_spurious());
    return 0;
}

static int cmd_uptime(int argc, char **argv)
{
    (void)argc; (void)argv;
    kprintf("up %u ticks (%u ms)\n", tick_now(), ticks_to_ms(tick_now()));
    return 0;
}

static int cmd_trace(int argc, char **argv)
{
    uint32_t n = 16;
    if (argc > 1 && !kparse_u32(argv[1], &n)) return TS_EINVAL;
    trace_dump(n);
    return 0;
}

static int cmd_sleep(int argc, char **argv)
{
    uint32_t n;
    if (argc < 2 || !kparse_u32(argv[1], &n)) return TS_EINVAL;
    thread_sleep(n);
    kprintf("slept %u ticks\n", n);
    return 0;
}

static int cmd_echo(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) kprintf("%s%s", argv[i], (i + 1 < argc) ? " " : "");
    kprintf("\n");
    return 0;
}

static void child(void *arg)
{
    thread_sleep(5);
    kprintf("child %u finished\n", (uint32_t)(uintptr_t)arg);
}

static int cmd_spawn(int argc, char **argv)
{
    uint32_t n = 1;
    if (argc > 1 && (!kparse_u32(argv[1], &n) || n == 0 || n > 4)) return TS_EINVAL;
    for (uint32_t i = 0; i < n; i++)
        if (!thread_create("child", child, (void *)(uintptr_t)(i + 1), PRIO_NORMAL, 1024, THREAD_DETACHED))
            return TS_ENOMEM;
    kprintf("spawned %u thread(s)\n", n);
    return 0;
}

static int cmd_dma(int argc, char **argv)
{
    uint32_t len = 256;
    if (argc > 1 && (!kparse_u32(argv[1], &len) || len == 0 || (len & 3u) || len > 2048)) return TS_EINVAL;

    uint32_t *src = (uint32_t *)kmalloc(len);
    uint32_t *dst = (uint32_t *)kmalloc(len);
    if (!src || !dst) { kfree(src); kfree(dst); return TS_ENOMEM; }
    for (uint32_t i = 0; i < len / 4; i++) { src[i] = 0xC0DE0000u + i; dst[i] = 0; }

    dma_addr_t s = dma_map(src, len, DMA_TO_DEVICE);
    dma_addr_t d = dma_map(dst, len, DMA_FROM_DEVICE);
    int rc = TS_ENOMEM;
    if (s && d) rc = dma_memcpy(d, s, len, ms_to_ticks(2000));
    kprintf("dma %u bytes, iova %p -> %p: ", len, (void *)(uintptr_t)s, (void *)(uintptr_t)d);
    if (d) dma_unmap(d, len);
    if (s) dma_unmap(s, len);

    if (rc == TS_OK)
        for (uint32_t i = 0; i < len / 4; i++)
            if (dst[i] != src[i]) { rc = TS_EIO; break; }
    kprintf("%s\n", rc == TS_OK ? "ok" : ts_strerror(rc));
    kfree(src);
    kfree(dst);
    return 0;
}

static int cmd_iommu(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct iommu_stats s;
    struct dma_stats d;
    iommu_get_stats(&s);
    dma_get_stats(&d);
    kprintf("iommu: %u pages mapped, tlb %u hits / %u misses, %u faults (last type %u addr 0x%x)\n",
            s.mapped_pages, s.tlb_hits, s.tlb_misses, s.faults, s.last_fault_type, s.last_fault_addr);
    kprintf("dma: %u transfers, %u bytes, %u errors, %u maps, %u unmaps\n",
            d.transfers, d.bytes, d.errors, d.maps, d.unmaps);
    return 0;
}

static int cmd_uart(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct uart_stats s;
    uart_get_stats(&s);
    kprintf("uart: tx %u bytes (%u irqs), rx %u bytes (%u irqs), %u overruns, %u dropped\n",
            s.tx_bytes, s.tx_irqs, s.rx_bytes, s.rx_irqs, s.rx_overrun, s.rx_dropped);
    return 0;
}

static int cmd_panic(int argc, char **argv)
{
    (void)argc; (void)argv;
    panic("shell requested panic");
}

static int cmd_exit(int argc, char **argv)
{
    uint32_t code = 0;
    if (argc > 1 && !kparse_u32(argv[1], &code)) return TS_EINVAL;
    kprintf("bye\n");
    kernel_exit(code);
}

static const struct cmd cmds[] = {
    { "help",   "list commands",                    cmd_help   },
    { "ps",     "threads",                          cmd_ps     },
    { "mem",    "heap and page statistics",         cmd_mem    },
    { "irq",    "interrupt counters",               cmd_irq    },
    { "uptime", "ticks since boot",                 cmd_uptime },
    { "trace",  "trace [n]: last n kernel events",  cmd_trace  },
    { "sleep",  "sleep <ticks>",                    cmd_sleep  },
    { "echo",   "echo text",                        cmd_echo   },
    { "spawn",  "spawn [n]: start detached threads", cmd_spawn },
    { "dma",    "dma [bytes]: IOMMU-mapped DMA self-test", cmd_dma },
    { "iommu",  "IOMMU and DMA statistics",         cmd_iommu  },
    { "uart",   "UART statistics",                  cmd_uart   },
    { "panic",  "crash on purpose",                 cmd_panic  },
    { "exit",   "exit [code]: end the run",         cmd_exit   },
};

static int cmd_help(int argc, char **argv)
{
    (void)argc; (void)argv;
    for (unsigned i = 0; i < ARRAY_SIZE(cmds); i++) kprintf("  %-7s %s\n", cmds[i].name, cmds[i].help);
    return 0;
}

/* ---------------- line editor and dispatcher ---------------- */
static int read_line(char *buf, int max)
{
    int n = 0;
    for (;;) {
        int c = uart_getc(TICKS_FOREVER);
        if (c < 0) continue;
        if (c == '\r' || c == '\n') {
            kprintf("\n");
            buf[n] = '\0';
            return n;
        }
        if (c == 0x08 || c == 0x7F) {
            if (n > 0) { n--; kprintf("\b \b"); }
            continue;
        }
        if (c < 0x20) continue;
        if (n < max - 1) {
            char ch = (char)c;
            buf[n++] = ch;
            console_write(&ch, 1);                     /* echo */
        }
    }
}

static void dispatch(char *line)
{
    char *argv[ARGV_MAX];
    int argc = 0;
    char *p = line;

    while (*p && argc < ARGV_MAX) {
        while (*p == ' ') *p++ = '\0';
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ') p++;
    }
    if (argc == 0) return;

    for (unsigned i = 0; i < ARRAY_SIZE(cmds); i++) {
        if (strcmp(argv[0], cmds[i].name) == 0) {
            int rc = cmds[i].fn(argc, argv);
            if (rc != 0) kprintf("error: %s\n", ts_strerror(rc));
            return;
        }
    }
    kprintf("unknown command: %s\n", argv[0]);
}

void shell_run(void)
{
    char line[LINE_MAX];

    kprintf("\ntsos shell: type 'help'\n");
    for (;;) {
        kprintf("tsh> ");
        if (read_line(line, sizeof(line)) > 0) dispatch(line);
    }
}
