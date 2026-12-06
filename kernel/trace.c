/* kernel/trace.c : event ring buffer */
#include <tsos/trace.h>
#include <tsos/sync.h>
#include <tsos/klog.h>
#include <tsos/config.h>
#include <tsos/arch.h>

_Static_assert((CONFIG_TRACE_ENTRIES & (CONFIG_TRACE_ENTRIES - 1)) == 0, "trace size must be a power of two");
#define MASK (CONFIG_TRACE_ENTRIES - 1)

static struct trace_entry ring[CONFIG_TRACE_ENTRIES];
static uint32_t total;

void trace_event(uint32_t ev, uint32_t a, uint32_t b)
{
    uint32_t f = critical_enter();
    struct trace_entry *e = &ring[total & MASK];
    e->cycle = arch_cycles();
    e->seq = total;
    e->ev = ev;
    e->a = a;
    e->b = b;
    total++;
    critical_exit(f);
}

uint32_t trace_total(void) { return total; }

bool trace_get(uint32_t back, struct trace_entry *out)
{
    uint32_t f = critical_enter();
    bool ok = (back < total) && (back < CONFIG_TRACE_ENTRIES);
    if (ok) *out = ring[(total - 1 - back) & MASK];
    critical_exit(f);
    return ok;
}

void trace_clear(void)
{
    uint32_t f = critical_enter();
    total = 0;
    critical_exit(f);
}

const char *trace_event_name(uint32_t ev)
{
    switch (ev) {
    case TR_SWITCH: return "switch";
    case TR_IRQ:    return "irq";
    case TR_BLOCK:  return "block";
    case TR_WAKE:   return "wake";
    case TR_SLEEP:  return "sleep";
    case TR_USER:   return "user";
    case TR_PANIC:  return "panic";
    default:        return "?";
    }
}

void trace_dump(uint32_t n)
{
    if (n > CONFIG_TRACE_ENTRIES) n = CONFIG_TRACE_ENTRIES;
    if (n > total) n = total;

    for (uint32_t back = n; back-- > 0;) {
        struct trace_entry e;
        if (trace_get(back, &e))
            kprintf("%5u %8u %-6s %u %u\n", e.seq, e.cycle, trace_event_name(e.ev), e.a, e.b);
    }
}
