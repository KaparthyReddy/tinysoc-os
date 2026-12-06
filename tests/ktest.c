/* tests/ktest.c : test runner */
#include "ktest.h"
#include <tsos/dev/iommu.h>

static void fail_prefix(const char *file, int line)
{
    kprintf("    ASSERT FAILED (%s:%u): ", file, (uint32_t)line);
}

void ktest_fail(const char *file, int line, const char *expr)
{
    fail_prefix(file, line);
    kprintf("%s\n", expr);
}

void ktest_fail_eq(const char *file, int line, const char *expr, uint32_t got, uint32_t expected)
{
    fail_prefix(file, line);
    kprintf("%s\n      got      0x%08x\n      expected 0x%08x\n", expr, got, expected);
}

struct snap {
    uint32_t heap_used, threads, iova_free, pages;
    uint8_t  prio;
};

static void take(struct snap *s)
{
    struct heap_stats h;
    heap_get_stats(&h);
    s->heap_used = h.used;
    s->threads   = thread_count();
    s->iova_free = iova_free_pages();
    s->pages     = page_free_count();
    s->prio      = thread_current()->base_prio;
}

static int sanity(const struct snap *b, const struct snap *a)
{
    int bad = 0;

    if (a->heap_used != b->heap_used) { kprintf("    LEAK: heap %d bytes\n", (int)a->heap_used - (int)b->heap_used); bad = 1; }
    if (a->threads != b->threads)     { kprintf("    LEAK: %d thread(s)\n", (int)a->threads - (int)b->threads); bad = 1; }
    if (a->iova_free != b->iova_free) { kprintf("    LEAK: %d IOVA page(s)\n", (int)b->iova_free - (int)a->iova_free); bad = 1; }
    if (a->pages != b->pages)         { kprintf("    LEAK: %d pool page(s)\n", (int)b->pages - (int)a->pages); bad = 1; }
    int hc = heap_check();
    if (hc != 0)                      { kprintf("    heap corruption: %d problem(s)\n", hc); bad = 1; }
    if (!arch_irq_enabled())          { kprintf("    interrupts left disabled\n"); arch_irq_enable(); bad = 1; }
    if (thread_current()->base_prio != b->prio) {
        kprintf("    main thread priority left changed\n");
        thread_set_priority(thread_current(), b->prio);
        bad = 1;
    }
    return bad;
}

void ktest_run(const struct ktest_case *cases, unsigned n)
{
    unsigned failed = 0;

    kprintf("\n=== tsos kernel tests (%u) ===\n", n);
    for (unsigned i = 0; i < n; i++) {
        struct snap before, after;

        thread_sleep(2);                            /* let leftovers of the previous test settle */
        take(&before);
        kprintf("[RUN ] %s\n", cases[i].name);

        int rc = cases[i].fn();

        thread_sleep(2);                            /* detached threads get reaped by the idle thread */
        take(&after);
        if (sanity(&before, &after)) rc = rc ? rc : 1;

        kprintf(rc == 0 ? "[PASS] %s\n" : "[FAIL] %s\n", cases[i].name);
        if (rc) failed++;
    }
    kprintf("=== %u/%u passed ===\n", n - failed, n);
    kernel_exit(failed);
}
