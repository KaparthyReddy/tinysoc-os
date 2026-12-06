/* include/tsos/irq.h : external interrupt framework (INTC claim/complete) */
#ifndef TSOS_IRQ_H
#define TSOS_IRQ_H

#include <tsos/types.h>

/* Handlers run in interrupt context on the IRQ stack with interrupts masked:
 * they must not block. Level-sensitive devices must drop their request line in the handler. */
typedef void (*irq_handler_t)(void *arg);

void     intc_init(void);
int      irq_register(unsigned src, irq_handler_t fn, void *arg);
void     irq_enable(unsigned src);
void     irq_disable(unsigned src);
uint32_t irq_count(unsigned src);
uint32_t irq_spurious(void);
void     irq_dispatch(void);                 /* called from kernel_trap on an external interrupt */

#endif /* TSOS_IRQ_H */
