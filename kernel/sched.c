/* kernel/sched.c : priority scheduler, tick processing and the trap dispatcher.
 *
 * Rules:
 *  - 8 priority levels, one FIFO ready queue each; the highest non-empty level runs.
 *  - A thread that is preempted by a higher-priority wakeup goes back to the HEAD of its queue,
 *    one that yields or uses up its time slice goes to the TAIL.
 *  - All data structures are protected by masking interrupts; everything in this file that
 *    changes scheduler state runs with interrupts masked (thread context via critical_enter(),
 *    or interrupt context).
 */
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/kernel.h>
#include <tsos/klib.h>
#include <tsos/klog.h>
#include <tsos/trace.h>
#include <tsos/timer.h>
#include <tsos/irq.h>
#include "internal.h"

struct thread *g_current;

static struct list ready_q[CONFIG_PRIO_LEVELS];
static uint32_t    ready_bitmap;
static struct list sleep_list;               /* sorted by wake_tick (wrap-safe compare) */
static volatile tick_t g_ticks;

static bool g_started;
static bool g_in_isr;
static bool g_need_resched;
static bool g_resched_head;                  /* preempted by a higher-priority wakeup */
static bool g_yield_tail;                    /* voluntary yield or time slice used up */

/* ------------------------------------------------------------------ */
/* ready queues                                                        */
/* ------------------------------------------------------------------ */
static void ready_update_bitmap(void)
{
    uint32_t m = 0;
    for (unsigned p = 0; p < CONFIG_PRIO_LEVELS; p++)
        if (!list_empty(&ready_q[p])) m |= 1u << p;
    ready_bitmap = m;
}

static void ready_add(struct thread *t, bool head)
{
    t->state = T_READY;
    if (head) list_add_head(&ready_q[t->prio], &t->sched_node);
    else      list_add_tail(&ready_q[t->prio], &t->sched_node);
    ready_bitmap |= 1u << t->prio;
}

static void ready_del(struct thread *t)
{
    list_del(&t->sched_node);
    ready_update_bitmap();
}

static int highest_ready(void)
{
    for (int p = CONFIG_PRIO_LEVELS - 1; p >= 0; p--)
        if (ready_bitmap & (1u << p)) return p;
    return -1;
}

void sched_init(void)
{
    for (unsigned p = 0; p < CONFIG_PRIO_LEVELS; p++) list_init(&ready_q[p]);
    list_init(&sleep_list);
    ready_bitmap = 0;
    g_ticks = 0;
}

void sched_request_resched(bool preempt)
{
    g_need_resched = true;
    if (preempt) g_resched_head = true;
    else         g_yield_tail = true;
}

void sched_make_ready(struct thread *t)
{
    ready_add(t, false);
    trace_event(TR_WAKE, t->id, 0);
    if (g_current && t->prio > g_current->prio) sched_request_resched(true);
}

void sched_requeue(struct thread *t)
{
    if (t->state != T_READY) return;
    ready_del(t);
    ready_add(t, false);
    if (g_current && t->prio > g_current->prio) sched_request_resched(true);
}

void sched_reeval(void)
{
    if (g_current && highest_ready() > (int)g_current->prio) sched_request_resched(true);
}

void sched_preempt_point(void)
{
    if (!g_started || g_in_isr || !g_need_resched) return;
    if (!arch_irq_enabled()) return;          /* caller is in a critical section: stays pending */
    arch_yield();
}

bool in_isr(void)         { return g_in_isr; }
bool sched_running(void)  { return g_started; }

/* ------------------------------------------------------------------ */
/* sleeping and time                                                   */
/* ------------------------------------------------------------------ */
void sleep_insert(struct thread *t, tick_t wake_tick)
{
    struct list_node *pos;

    t->wake_tick = wake_tick;
    t->in_sleep_list = true;
    list_for_each(pos, &sleep_list) {
        struct thread *o = list_entry(pos, struct thread, sleep_node);
        if ((int32_t)(o->wake_tick - wake_tick) > 0) {
            list_insert_after(pos->prev, &t->sleep_node);     /* insert before pos */
            return;
        }
    }
    list_add_tail(&sleep_list, &t->sleep_node);
}

void sleep_remove(struct thread *t)
{
    if (t->in_sleep_list) {
        list_del(&t->sleep_node);
        t->in_sleep_list = false;
    }
}

tick_t tick_now(void) { return g_ticks; }

tick_t ms_to_ticks(uint32_t ms)
{
    tick_t t = (ms * CONFIG_TICK_HZ + 999u) / 1000u;
    return (ms && !t) ? 1u : t;
}

uint32_t ticks_to_ms(tick_t ticks) { return (ticks * 1000u) / CONFIG_TICK_HZ; }

/* a sleep or a timed wait ran out */
static void wake_timed_out(struct thread *t)
{
    sleep_remove(t);
    if (t->state == T_SLEEPING) {
        t->wait_result = TS_OK;
        sched_make_ready(t);
    } else if (t->state == T_BLOCKED) {
        struct mutex *m = t->blocked_mutex;
        list_del(&t->sched_node);
        t->waiting_on = NULL;
        t->blocked_mutex = NULL;
        t->wait_result = TS_ETIMEDOUT;
        sched_make_ready(t);
        if (m) mutex_waiter_gone(m);          /* the owner may drop an inherited priority */
    }
}

void sched_tick(void)
{
    g_ticks++;
    if (g_current) g_current->run_ticks++;

    while (!list_empty(&sleep_list)) {
        struct thread *t = list_entry(sleep_list.head.next, struct thread, sleep_node);
        if ((int32_t)(t->wake_tick - g_ticks) > 0) break;
        wake_timed_out(t);
    }

    ktimer_run();

    if (g_current && g_current->state == T_RUNNING) {
        if (g_current->slice_left > 0) g_current->slice_left--;
        if (g_current->slice_left == 0) {
            if (highest_ready() >= (int)g_current->prio) sched_request_resched(false);
            else g_current->slice_left = CONFIG_SLICE_TICKS;
        }
    }
}

void thread_yield(void)
{
    uint32_t f = critical_enter();
    sched_request_resched(false);
    critical_exit(f);
    arch_yield();
}

void thread_sleep(tick_t ticks)
{
    if (ticks == 0) { thread_yield(); return; }
    BUG_ON(in_isr() || !g_started);

    uint32_t f = critical_enter();
    struct thread *cur = g_current;
    cur->state = T_SLEEPING;
    cur->wait_result = TS_OK;
    sleep_insert(cur, tick_now() + ticks);
    trace_event(TR_SLEEP, cur->id, ticks);
    arch_yield();                              /* returns when the sleep is over */
    critical_exit(f);
}

/* ------------------------------------------------------------------ */
/* the switch                                                          */
/* ------------------------------------------------------------------ */
static void schedule(void)
{
    struct thread *prev = g_current;
    bool to_head = g_resched_head && !g_yield_tail;

    if (prev->state == T_RUNNING) ready_add(prev, to_head);
    g_resched_head = false;
    g_yield_tail = false;
    g_need_resched = false;

    int p = highest_ready();
    if (p < 0) panic("no runnable thread");

    struct thread *next = list_entry(ready_q[p].head.next, struct thread, sched_node);
    ready_del(next);
    next->state = T_RUNNING;

    if (next != prev) {
        trace_event(TR_SWITCH, prev->id, next->id);
        next->switches++;
    }
    if (next != prev || next->slice_left == 0) next->slice_left = CONFIG_SLICE_TICKS;
    g_current = next;
}

static void check_stack(const struct thread *t)
{
    if (!t->stack_base) return;
    uintptr_t lo = (uintptr_t)t->stack_base;
    uintptr_t hi = lo + t->stack_size;
    if (t->stack_base[0] != CONFIG_STACK_CANARY || (uintptr_t)t->sp < lo + 4 || (uintptr_t)t->sp >= hi)
        panic("stack overflow in thread '%s'", t->name);
}

/* Called by entry.S for every trap, on the IRQ stack, with interrupts masked.
 * Returns the frame to resume (possibly of another thread). */
struct trap_frame *kernel_trap(struct trap_frame *f, uint32_t cause, uint32_t tval)
{
    if (g_in_isr || !g_current) panic_exception(f, cause, tval);   /* trap inside the kernel, or too early */
    g_in_isr = true;

    g_current->sp = f;
    check_stack(g_current);

    if (cause & MCAUSE_INTERRUPT) {
        switch (cause & 0x7FFFFFFFu) {
        case IRQ_CODE_TIMER:
            trace_event(TR_IRQ, 0, 0);
            clint_ack_tick();
            sched_tick();
            break;
        case IRQ_CODE_EXT:
            irq_dispatch();
            break;
        case IRQ_CODE_SOFT:
            clint_clear_soft_irq();
            trace_event(TR_IRQ, 0xFF, 0);
            break;
        default:
            panic_exception(f, cause, tval);
        }
    } else if (cause == CAUSE_ECALL_M) {
        f->mepc += 4;                          /* resume after the ecall */
        g_need_resched = true;                 /* blocking, sleeping, yielding and exiting all come here */
    } else {
        panic_exception(f, cause, tval);
    }

    if (g_need_resched) schedule();

    g_in_isr = false;
    return g_current->sp;
}

void sched_start(void)
{
    int p = highest_ready();
    BUG_ON(p < 0);

    struct thread *t = list_entry(ready_q[p].head.next, struct thread, sched_node);
    ready_del(t);
    t->state = T_RUNNING;
    t->slice_left = CONFIG_SLICE_TICKS;
    t->switches++;
    g_current = t;
    g_started = true;
    trace_event(TR_SWITCH, 0xFF, t->id);

    csr_write(mie, MIE_MTIE | MIE_MEIE | MIE_MSIE);
    arch_start_first(t->sp);                   /* the frame's MPIE turns interrupts on at mret */
}
