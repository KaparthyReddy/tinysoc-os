/* apps/demo_prio_inversion.c : priority inversion with and without priority inheritance.
 *
 *   low (prio 2)    : takes the lock and holds it for 8 CPU ticks
 *   high (prio 6)   : wakes at tick 2, asks for the lock
 *   medium (prio 4) : wakes at tick 3 and computes for 20 CPU ticks, never touching the lock
 *
 * With a plain semaphore as the lock the medium thread starves the low one, so the high-priority
 * thread waits for medium's whole run (classic inversion). With the kernel mutex the low thread
 * inherits priority 6 while high waits, finishes its critical section at once and high gets the
 * lock after about the remaining hold time. The demo checks both outcomes and exits with the result. */
#include <tsos/kernel.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/klog.h>

#define HOLD_TICKS  8
#define MED_TICKS   20

struct ctx {
    bool             use_mutex;
    struct mutex     m;
    struct semaphore s;
    tick_t           delay;          /* how long the high-priority thread waited for the lock */
};

static void lock(struct ctx *c)   { if (c->use_mutex) mutex_lock(&c->m, TICKS_FOREVER); else sem_wait(&c->s, TICKS_FOREVER); }
static void unlock(struct ctx *c) { if (c->use_mutex) mutex_unlock(&c->m); else sem_post(&c->s); }

/* consume CPU time as the tick sees it (only ticks while this thread is running count) */
static void burn_cpu(tick_t ticks)
{
    volatile uint32_t *rt = &thread_current()->run_ticks;
    uint32_t start = *rt;
    while ((*rt - start) < ticks) __asm__ volatile ("nop");
}

static void low_fn(void *arg)
{
    struct ctx *c = (struct ctx *)arg;
    lock(c);
    burn_cpu(HOLD_TICKS);
    unlock(c);
}

static void high_fn(void *arg)
{
    struct ctx *c = (struct ctx *)arg;
    thread_sleep(2);
    tick_t t0 = tick_now();
    lock(c);
    c->delay = tick_now() - t0;
    unlock(c);
}

static void med_fn(void *arg)
{
    (void)arg;
    thread_sleep(3);
    burn_cpu(MED_TICKS);
}

static tick_t run_scenario(bool use_mutex)
{
    struct ctx c;
    c.use_mutex = use_mutex;
    c.delay = 0;
    mutex_init(&c.m);
    sem_init(&c.s, 1);

    struct thread *lo = thread_create("low",  low_fn,  &c, PRIO_LOW,    1024, 0);
    struct thread *hi = thread_create("high", high_fn, &c, PRIO_HIGH,   1024, 0);
    struct thread *md = thread_create("med",  med_fn,  &c, PRIO_NORMAL, 1024, 0);
    if (!lo || !hi || !md) panic("demo: cannot create threads");

    thread_join(lo, NULL, TICKS_FOREVER);
    thread_join(hi, NULL, TICKS_FOREVER);
    thread_join(md, NULL, TICKS_FOREVER);
    return c.delay;
}

void app_main(void *arg)
{
    (void)arg;
    int failures = 0;

    kprintf("\nprio-inversion demo: hold %d ticks, medium thread computes %d ticks\n", HOLD_TICKS, MED_TICKS);

    tick_t d_sem = run_scenario(false);
    kprintf("  binary semaphore as lock : high waited %u ticks\n", d_sem);

    tick_t d_mtx = run_scenario(true);
    kprintf("  mutex with inheritance   : high waited %u ticks\n", d_mtx);

    if (d_sem < MED_TICKS) { kprintf("  FAIL: expected inversion (>= %d ticks) with the semaphore\n", MED_TICKS); failures++; }
    if (d_mtx > HOLD_TICKS + 2) { kprintf("  FAIL: inheritance should bound the wait to the hold time\n"); failures++; }
    if (d_mtx + 5 > d_sem) { kprintf("  FAIL: mutex was not clearly better than the semaphore\n"); failures++; }

    kprintf(failures ? "demo FAILED\n" : "demo PASSED: inheritance removed the inversion\n");
    kernel_exit((uint32_t)failures);
}
