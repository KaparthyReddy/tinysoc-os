/* tests/t_sched.c : threads, priorities, round-robin, sleeping, exit/join, reaping */
#include "ktest.h"

static volatile uint32_t log_buf[16];
static volatile uint32_t log_n;
static volatile uint32_t flag;
static struct semaphore gate;

static void log_reset(void) { log_n = 0; }
static void log_add(uint32_t v)
{
    uint32_t f = critical_enter();
    if (log_n < 16) log_buf[log_n] = v;
    log_n++;
    critical_exit(f);
}

static void log_arg_fn(void *arg)   { log_add((uint32_t)(uintptr_t)arg); }
static void exit_code_fn(void *arg) { thread_exit((int)(uintptr_t)arg); }
static void set_flag_fn(void *arg)  { (void)arg; flag = 1; }
static void gate_fn(void *arg)      { (void)arg; sem_wait(&gate, TICKS_FOREVER); }
static void sleep5_fn(void *arg)    { (void)arg; thread_sleep(5); }

KTEST(create_join_exit_code)
{
    unsigned base = thread_count();
    struct thread *t = thread_create("worker", exit_code_fn, (void *)(uintptr_t)42, PRIO_LOW, 0, 0);
    KASSERT(t != NULL);
    int code = 0;
    KASSERT_EQ(thread_join(t, &code, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(code, 42);
    KASSERT_EQ(thread_count(), base);
    return 0;
}

KTEST(thread_returns_normally)
{
    flag = 0;
    struct thread *t = thread_create("ret", set_flag_fn, NULL, PRIO_LOW, 0, 0);
    KASSERT(t != NULL);
    int code = -1;
    KASSERT_EQ(thread_join(t, &code, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(flag, 1u);
    KASSERT_EQ(code, 0);                           /* falling off the end exits with code 0 */
    return 0;
}

KTEST(priority_ordering)
{
    log_reset();
    struct thread *lo = thread_create("lo", log_arg_fn, (void *)1, PRIO_LOW, 0, 0);
    struct thread *hi = thread_create("hi", log_arg_fn, (void *)3, PRIO_HIGH, 0, 0);
    KASSERT(lo && hi);
    KASSERT_EQ(log_n, 1u);                         /* only the high-priority thread ran so far */
    KASSERT_EQ(log_buf[0], 3u);

    struct thread *same = thread_create("same", log_arg_fn, (void *)2, PRIO_NORMAL, 0, 0);
    KASSERT(same != NULL);
    KASSERT_EQ(log_n, 1u);                         /* equal priority does not preempt */

    KASSERT_EQ(thread_join(lo, NULL, TICKS_FOREVER), TS_OK);   /* main blocks: same (4) then lo (2) run */
    KASSERT_EQ(thread_join(same, NULL, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(thread_join(hi, NULL, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(log_n, 3u);
    KASSERT_EQ(log_buf[1], 2u);
    KASSERT_EQ(log_buf[2], 1u);
    return 0;
}

static volatile uint32_t rr_stop;
static volatile uint32_t rr_count[2];
static void rr_fn(void *arg)
{
    uint32_t i = (uint32_t)(uintptr_t)arg;
    while (!rr_stop) rr_count[i]++;
}

KTEST(round_robin_same_priority)
{
    rr_stop = 0;
    rr_count[0] = rr_count[1] = 0;
    KASSERT_EQ(thread_set_priority(thread_current(), PRIO_HIGH), TS_OK);

    struct thread *a = thread_create("rr0", rr_fn, (void *)0, PRIO_NORMAL, 0, 0);
    struct thread *b = thread_create("rr1", rr_fn, (void *)1, PRIO_NORMAL, 0, 0);
    KASSERT(a && b);

    thread_sleep(30);                              /* the two compete for the CPU */
    uint32_t sw_a = a->switches, sw_b = b->switches;
    rr_stop = 1;
    thread_set_priority(thread_current(), PRIO_NORMAL);
    thread_join(a, NULL, TICKS_FOREVER);
    thread_join(b, NULL, TICKS_FOREVER);

    uint32_t c0 = rr_count[0], c1 = rr_count[1], total = c0 + c1;
    KASSERT(c0 > 0 && c1 > 0);
    KASSERT(c0 > total / 5 && c1 > total / 5);     /* neither starved */
    KASSERT(sw_a >= 3 && sw_b >= 3);               /* time slices really rotated them */
    return 0;
}

KTEST(sleep_accuracy)
{
    tick_t t0 = tick_now();
    thread_sleep(5);
    tick_t dt = tick_now() - t0;
    KASSERT(dt >= 5 && dt <= 6);

    t0 = tick_now();
    thread_sleep(0);                               /* a plain yield */
    KASSERT((tick_now() - t0) <= 1);
    return 0;
}

static void sleeper_fn(void *arg)
{
    static const tick_t d[] = { 0, 6, 2, 4 };
    uint32_t id = (uint32_t)(uintptr_t)arg;
    thread_sleep(d[id]);
    log_add(id);
}

KTEST(sleep_wake_order)
{
    struct thread *t[3];
    log_reset();
    for (int i = 0; i < 3; i++) {
        t[i] = thread_create("sleeper", sleeper_fn, (void *)(uintptr_t)(i + 1), PRIO_NORMAL, 0, 0);
        KASSERT(t[i] != NULL);
    }
    for (int i = 0; i < 3; i++) thread_join(t[i], NULL, TICKS_FOREVER);
    KASSERT_EQ(log_n, 3u);
    KASSERT_EQ(log_buf[0], 2u);                    /* slept 2 ticks */
    KASSERT_EQ(log_buf[1], 3u);                    /* slept 4 ticks */
    KASSERT_EQ(log_buf[2], 1u);                    /* slept 6 ticks */
    return 0;
}

static void yield_fn(void *arg)
{
    for (int i = 0; i < 4; i++) {
        log_add((uint32_t)(uintptr_t)arg);
        thread_yield();
    }
}

KTEST(yield_interleave)
{
    struct thread *t[3];
    log_reset();
    KASSERT_EQ(thread_set_priority(thread_current(), PRIO_HIGH), TS_OK);
    for (int i = 0; i < 3; i++) {
        t[i] = thread_create("y", yield_fn, (void *)(uintptr_t)(i + 1), PRIO_NORMAL, 0, 0);
        KASSERT(t[i] != NULL);
    }
    for (int i = 0; i < 3; i++) thread_join(t[i], NULL, TICKS_FOREVER);
    thread_set_priority(thread_current(), PRIO_NORMAL);

    KASSERT_EQ(log_n, 12u);
    uint32_t counts[4] = { 0, 0, 0, 0 }, run = 1, maxrun = 1;
    for (int i = 0; i < 12; i++) {
        counts[log_buf[i]]++;
        if (i > 0 && log_buf[i] == log_buf[i - 1]) { run++; if (run > maxrun) maxrun = run; }
        else run = 1;
    }
    KASSERT_EQ(counts[1], 4u);
    KASSERT_EQ(counts[2], 4u);
    KASSERT_EQ(counts[3], 4u);
    KASSERT(maxrun <= 2);                          /* yielding really hands the CPU to the others */
    return 0;
}

KTEST(stack_usage)
{
    struct thread *t = thread_create("stk", sleep5_fn, NULL, PRIO_NORMAL, 1024, 0);
    KASSERT(t != NULL);
    thread_sleep(2);                               /* it has started and is sleeping */
    uint32_t unused = thread_stack_unused(t);
    KASSERT(unused > 200 && unused < 900);
    KASSERT_EQ(thread_join(t, NULL, TICKS_FOREVER), TS_OK);
    return 0;
}

KTEST(thread_table_exhaustion)
{
    struct thread *t[CONFIG_MAX_THREADS];
    unsigned n = 0, base = thread_count();

    sem_init(&gate, 0);
    while (n < CONFIG_MAX_THREADS) {
        struct thread *x = thread_create("gate", gate_fn, NULL, PRIO_LOW, 512, 0);
        if (!x) break;
        t[n++] = x;
    }
    KASSERT(n >= 8);
    KASSERT_EQ(thread_count(), CONFIG_MAX_THREADS);
    KASSERT(thread_create("one-too-many", gate_fn, NULL, PRIO_LOW, 512, 0) == NULL);

    thread_sleep(2);                               /* all of them block on the semaphore */
    for (unsigned i = 0; i < n; i++) sem_post(&gate);
    for (unsigned i = 0; i < n; i++) KASSERT_EQ(thread_join(t[i], NULL, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(thread_count(), base);
    return 0;
}

KTEST(detached_thread_reaped)
{
    unsigned base = thread_count();
    flag = 0;
    struct thread *t = thread_create("det", set_flag_fn, NULL, PRIO_LOW, 0, THREAD_DETACHED);
    KASSERT(t != NULL);
    KASSERT(WAIT_UNTIL(thread_count() == base, 10));   /* the idle thread reclaims it */
    KASSERT_EQ(flag, 1u);
    return 0;
}

KTEST(join_errors)
{
    unsigned base = thread_count();
    sem_init(&gate, 0);

    KASSERT_EQ(thread_join(thread_current(), NULL, NO_WAIT), TS_EINVAL);
    KASSERT_EQ(thread_join(NULL, NULL, NO_WAIT), TS_EINVAL);

    struct thread *d = thread_create("det", gate_fn, NULL, PRIO_NORMAL, 0, THREAD_DETACHED);
    KASSERT(d != NULL);
    KASSERT_EQ(thread_join(d, NULL, NO_WAIT), TS_EINVAL);      /* detached threads cannot be joined */

    struct thread *t = thread_create("gate", gate_fn, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(t != NULL);
    thread_sleep(1);
    KASSERT_EQ(thread_join(t, NULL, NO_WAIT), TS_ETIMEDOUT);   /* still running */
    tick_t t0 = tick_now();
    KASSERT_EQ(thread_join(t, NULL, 2), TS_ETIMEDOUT);
    KASSERT((tick_now() - t0) >= 2);

    sem_post(&gate);
    sem_post(&gate);
    KASSERT_EQ(thread_join(t, NULL, TICKS_FOREVER), TS_OK);
    KASSERT(WAIT_UNTIL(thread_count() == base, 10));
    return 0;
}

KTEST(set_priority_preempts)
{
    flag = 0;
    struct thread *t = thread_create("late-high", set_flag_fn, NULL, PRIO_LOW, 0, 0);
    KASSERT(t != NULL);
    KASSERT_EQ(flag, 0u);                          /* low priority: has not run */
    KASSERT_EQ(thread_set_priority(t, PRIO_HIGH), TS_OK);
    KASSERT_EQ(flag, 1u);                          /* raised above us: ran immediately */
    KASSERT_EQ(thread_join(t, NULL, TICKS_FOREVER), TS_OK);
    KASSERT_EQ(thread_set_priority(thread_current(), CONFIG_PRIO_LEVELS), TS_EINVAL);
    return 0;
}

KTEST(tick_matches_hardware_timer)
{
    uint64_t m0 = clint_mtime();
    tick_t   t0 = tick_now();
    thread_sleep(10);
    uint64_t m1 = clint_mtime();
    tick_t   t1 = tick_now();

    uint32_t dm = (uint32_t)(m1 - m0), dt = t1 - t0, tc = clint_tick_cycles();
    KASSERT(dt >= 10 && dt <= 11);
    KASSERT(dm >= (dt - 1) * tc && dm <= (dt + 1) * tc);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(create_join_exit_code), KCASE(thread_returns_normally), KCASE(priority_ordering),
    KCASE(round_robin_same_priority), KCASE(sleep_accuracy), KCASE(sleep_wake_order),
    KCASE(yield_interleave), KCASE(stack_usage), KCASE(thread_table_exhaustion),
    KCASE(detached_thread_reaped), KCASE(join_errors), KCASE(set_priority_preempts),
    KCASE(tick_matches_hardware_timer),
};
KTEST_MAIN(cases)
