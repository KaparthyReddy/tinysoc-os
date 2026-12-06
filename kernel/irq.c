/* kernel/irq.c : external interrupt framework on top of the INTC claim/complete protocol */
#include <tsos/irq.h>
#include <tsos/sync.h>
#include <tsos/trace.h>
#include <tsos/soc.h>
#include <tsos/klib.h>

static struct {
    irq_handler_t fn;
    void         *arg;
    uint32_t      count;
} handlers[IRQ_NUM_SRC];

static uint32_t spurious;

void intc_init(void)
{
    INTC_ENABLE = 0;
    for (unsigned id = 1; id < IRQ_NUM_SRC; id++) INTC_CLAIM = id;   /* complete anything left in service */
    memset(handlers, 0, sizeof(handlers));
    spurious = 0;
}

int irq_register(unsigned src, irq_handler_t fn, void *arg)
{
    if (src == 0 || src >= IRQ_NUM_SRC || !fn) return TS_EINVAL;

    uint32_t f = critical_enter();
    if (handlers[src].fn) { critical_exit(f); return TS_EBUSY; }
    handlers[src].fn = fn;
    handlers[src].arg = arg;
    handlers[src].count = 0;
    critical_exit(f);
    return TS_OK;
}

void irq_enable(unsigned src)
{
    if (src == 0 || src >= IRQ_NUM_SRC) return;
    uint32_t f = critical_enter();
    INTC_ENABLE = INTC_ENABLE | BIT(src);
    critical_exit(f);
}

void irq_disable(unsigned src)
{
    if (src == 0 || src >= IRQ_NUM_SRC) return;
    uint32_t f = critical_enter();
    INTC_ENABLE = INTC_ENABLE & ~BIT(src);
    critical_exit(f);
}

uint32_t irq_count(unsigned src) { return (src < IRQ_NUM_SRC) ? handlers[src].count : 0; }
uint32_t irq_spurious(void)      { return spurious; }

void irq_dispatch(void)
{
    uint32_t id;
    unsigned guard = 0;

    while ((id = INTC_CLAIM) != 0) {
        trace_event(TR_IRQ, id, 0);

        if (id < IRQ_NUM_SRC && handlers[id].fn && guard < 64) {
            handlers[id].count++;
            handlers[id].fn(handlers[id].arg);
        } else {
            /* no handler, or a level-sensitive source that its handler failed to quiet: shut it up */
            spurious++;
            INTC_ENABLE = INTC_ENABLE & ~BIT(id);
        }
        INTC_CLAIM = id;                       /* complete */
        guard++;
    }
}
