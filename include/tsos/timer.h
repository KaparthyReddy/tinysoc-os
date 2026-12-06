/* include/tsos/timer.h : tick source (CLINT) and software timers */
#ifndef TSOS_TIMER_H
#define TSOS_TIMER_H

#include <tsos/types.h>
#include <tsos/list.h>

/* ---- hardware ---- */
void     clint_init(void);
void     clint_ack_tick(void);               /* schedule the next tick */
uint64_t clint_mtime(void);
uint32_t clint_tick_cycles(void);
void     clint_raise_soft_irq(void);         /* machine software interrupt (self-IPI) */
void     clint_clear_soft_irq(void);

/* ---- software timers: callbacks run in the tick interrupt, so keep them short ---- */
struct ktimer {
    struct list_node node;
    tick_t   expires;
    tick_t   period;                          /* 0 = one-shot */
    void   (*fn)(void *arg);
    void    *arg;
    bool     active;
};

void ktimer_init(struct ktimer *t, void (*fn)(void *), void *arg);
void ktimer_start(struct ktimer *t, tick_t delay, tick_t period);
void ktimer_stop(struct ktimer *t);
void ktimer_run(void);                        /* called from the tick */

#endif /* TSOS_TIMER_H */
