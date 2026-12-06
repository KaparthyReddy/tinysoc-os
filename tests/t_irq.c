/* tests/t_irq.c : software timers, software interrupt, interrupt-to-thread wakeups, workqueue */
#include "ktest.h"

static volatile uint32_t fires, in_isr_seen;

static void cb_count(void *arg)
{
    (void)arg;
    fires++;
    if (in_isr()) in_isr_seen = 1;
}

KTEST(timer_oneshot)
{
    struct ktimer t;
    ktimer_init(&t, cb_count, NULL);
    fires = in_isr_seen = 0;

    ktimer_start(&t, 3, 0);
    KASSERT(t.active);
    thread_sleep(2);
    KASSERT_EQ(fires, 0u);
    thread_sleep(3);
    KASSERT_EQ(fires, 1u);
    thread_sleep(5);
    KASSERT_EQ(fires, 1u);                         /* one-shot */
    KASSERT(!t.active);
    KASSERT_EQ(in_isr_seen, 1u);                   /* callbacks run in interrupt context */
    return 0;
}

KTEST(timer_periodic_and_stop)
{
    struct ktimer t;
    ktimer_init(&t, cb_count, NULL);
    fires = 0;

    ktimer_start(&t, 2, 2);
    thread_sleep(11);
    ktimer_stop(&t);
    uint32_t n = fires;
    KASSERT(n >= 4 && n <= 6);
    thread_sleep(6);
    KASSERT_EQ(fires, n);                          /* stopped means stopped */
    KASSERT(!t.active);
    return 0;
}

KTEST(timer_restart_and_cancel)
{
    struct ktimer t;
    ktimer_init(&t, cb_count, NULL);
    fires = 0;

    ktimer_start(&t, 5, 0);
    ktimer_stop(&t);
    thread_sleep(8);
    KASSERT_EQ(fires, 0u);                         /* cancelled before it expired */

    ktimer_start(&t, 2, 0);
    ktimer_start(&t, 6, 0);                        /* restarting an active timer re-arms it */
    thread_sleep(4);
    KASSERT_EQ(fires, 0u);
    thread_sleep(4);
    KASSERT_EQ(fires, 1u);
    return 0;
}

static uint32_t count_soft_irqs(void)
{
    struct trace_entry e;
    uint32_t n = 0;
    for (uint32_t back = 0; trace_get(back, &e); back++)
        if (e.ev == TR_IRQ && e.a == 0xFF) n++;
    return n;
}

KTEST(soft_interrupt)
{
    trace_clear();
    KASSERT_EQ(count_soft_irqs(), 0u);
    clint_raise_soft_irq();
    KASSERT(WAIT_UNTIL(count_soft_irqs() == 1, 3));
    KASSERT_EQ(CLINT_MSIP, 0u);                    /* the handler cleared the request */
    return 0;
}

static void dummy_handler(void *arg) { (void)arg; }

KTEST(irq_register_errors)
{
    KASSERT_EQ(irq_register(0, dummy_handler, NULL), TS_EINVAL);              /* source 0 does not exist */
    KASSERT_EQ(irq_register(IRQ_NUM_SRC, dummy_handler, NULL), TS_EINVAL);
    KASSERT_EQ(irq_register(5, NULL, NULL), TS_EINVAL);
    KASSERT_EQ(irq_register(IRQ_SRC_UART, dummy_handler, NULL), TS_EBUSY);    /* the UART driver owns it */
    KASSERT_EQ(irq_register(6, dummy_handler, NULL), TS_OK);
    KASSERT_EQ(irq_register(6, dummy_handler, NULL), TS_EBUSY);
    KASSERT_EQ(irq_spurious(), 0u);
    return 0;
}

static struct semaphore isem;
static volatile uint32_t post_tick, woke, wake_tick_seen;

static void cb_post(void *arg)
{
    (void)arg;
    post_tick = tick_now();
    sem_post(&isem);
}

static void hi_wait_fn(void *arg)
{
    (void)arg;
    sem_wait(&isem, TICKS_FOREVER);
    wake_tick_seen = tick_now();
    woke = 1;
}

KTEST(isr_wakes_higher_priority_thread)
{
    struct ktimer t;
    sem_init(&isem, 0);
    ktimer_init(&t, cb_post, NULL);
    woke = 0;

    struct thread *hi = thread_create("hi-wait", hi_wait_fn, NULL, PRIO_HIGH, 0, 0);
    KASSERT(hi != NULL);                           /* runs at once and blocks on the semaphore */
    ktimer_start(&t, 3, 0);

    tick_t t0 = tick_now();
    while (!woke && (tick_now() - t0) < 20) { }    /* keep THIS thread running: the ISR must preempt it */
    KASSERT_EQ(woke, 1u);
    KASSERT(wake_tick_seen - post_tick <= 1);      /* woken right after the interrupt, not a tick later */
    KASSERT_EQ(thread_join(hi, NULL, TICKS_FOREVER), TS_OK);
    return 0;
}

static struct work w1;
static volatile uint32_t work_runs, work_in_isr, second_ret;
static struct thread *work_thread;

static void work_fn(struct work *w)
{
    (void)w;
    work_runs++;
    work_in_isr = in_isr() ? 1 : 0;
    work_thread = thread_current();
}

static void cb_sched_work(void *arg)
{
    work_schedule((struct work *)arg);
    second_ret = work_schedule((struct work *)arg) ? 1 : 0;   /* already pending */
}

KTEST(workqueue_defers_to_thread)
{
    struct ktimer t;
    work_init(&w1, work_fn);
    ktimer_init(&t, cb_sched_work, &w1);
    work_runs = work_in_isr = 0;
    second_ret = 99;

    uint32_t before = work_executed();
    ktimer_start(&t, 2, 0);
    KASSERT(WAIT_UNTIL(work_runs >= 1, 8));
    KASSERT_EQ(work_runs, 1u);                     /* scheduled twice, ran once */
    KASSERT_EQ(second_ret, 0u);
    KASSERT_EQ(work_in_isr, 0u);                   /* thread context, where it may block */
    KASSERT(work_thread && strcmp(work_thread->name, "kworker") == 0);
    KASSERT_EQ(work_executed(), before + 1);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(timer_oneshot), KCASE(timer_periodic_and_stop), KCASE(timer_restart_and_cancel),
    KCASE(soft_interrupt), KCASE(irq_register_errors), KCASE(isr_wakes_higher_priority_thread),
    KCASE(workqueue_defers_to_thread),
};
KTEST_MAIN(cases)
