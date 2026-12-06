/* tests/t_sync.c : mutex (incl. priority inheritance), semaphore, queue, event flags, completion */
#include "ktest.h"

#define FOREVER TICKS_FOREVER

/* ------------------------------------------------------------------ */
/* mutex                                                               */
/* ------------------------------------------------------------------ */
static struct mutex mx;
static volatile uint32_t shared;
static volatile int other_rc;

static void inc_fn(void *arg)
{
    (void)arg;
    for (int i = 0; i < 20; i++) {
        mutex_lock(&mx, FOREVER);
        uint32_t v = shared;
        thread_yield();                            /* invite a race inside the critical section */
        shared = v + 1;
        mutex_unlock(&mx);
    }
}

KTEST(mutex_mutual_exclusion)
{
    struct thread *t[3];
    mutex_init(&mx);
    shared = 0;
    for (int i = 0; i < 3; i++) {
        t[i] = thread_create("inc", inc_fn, NULL, PRIO_NORMAL, 0, 0);
        KASSERT(t[i] != NULL);
    }
    for (int i = 0; i < 3; i++) KASSERT_EQ(thread_join(t[i], NULL, FOREVER), TS_OK);
    KASSERT_EQ(shared, 60u);
    return 0;
}

static void timed_lock_fn(void *arg) { (void)arg; other_rc = mutex_lock(&mx, 3); }

KTEST(mutex_errors)
{
    mutex_init(&mx);
    other_rc = 99;
    KASSERT_EQ(mutex_lock(&mx, NO_WAIT), TS_OK);
    KASSERT_EQ(mutex_lock(&mx, NO_WAIT), TS_EDEADLK);           /* non-recursive */
    KASSERT_EQ(mutex_trylock(&mx), TS_EBUSY);

    struct thread *t = thread_create("timed", timed_lock_fn, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(t != NULL);
    KASSERT_EQ(thread_join(t, NULL, FOREVER), TS_OK);
    KASSERT_EQ(other_rc, TS_ETIMEDOUT);

    KASSERT_EQ(mutex_unlock(&mx), TS_OK);
    KASSERT_EQ(mutex_unlock(&mx), TS_EPERM);                    /* not the owner any more */
    KASSERT_EQ(mutex_trylock(&mx), TS_OK);
    KASSERT_EQ(mutex_unlock(&mx), TS_OK);
    return 0;
}

/* ------------------------------------------------------------------ */
/* priority inheritance                                                */
/* ------------------------------------------------------------------ */
static struct mutex pm;
static struct semaphore p_locked, p_release;
static volatile uint32_t high_got_lock, low_prio_after;

static void pi_low_fn(void *arg)
{
    (void)arg;
    mutex_lock(&pm, FOREVER);
    sem_post(&p_locked);
    sem_wait(&p_release, FOREVER);
    mutex_unlock(&pm);
    low_prio_after = thread_current()->prio;
}

static void pi_high_fn(void *arg)
{
    (void)arg;
    mutex_lock(&pm, FOREVER);
    high_got_lock = 1;
    mutex_unlock(&pm);
}

static void pi_setup(void)
{
    mutex_init(&pm);
    sem_init(&p_locked, 0);
    sem_init(&p_release, 0);
    high_got_lock = 0;
    low_prio_after = 99;
}

KTEST(priority_inheritance_basic)
{
    pi_setup();
    struct thread *lo = thread_create("pi-low", pi_low_fn, NULL, PRIO_LOW, 0, 0);
    KASSERT(lo != NULL);
    KASSERT_EQ(sem_wait(&p_locked, ms_to_ticks(500)), TS_OK);   /* low runs and takes the lock */

    struct thread *hi = thread_create("pi-high", pi_high_fn, NULL, PRIO_HIGH, 0, 0);   /* runs, blocks */
    KASSERT(hi != NULL);
    KASSERT_EQ(lo->prio, PRIO_HIGH);                            /* inherited */
    KASSERT_EQ(lo->base_prio, PRIO_LOW);
    KASSERT_EQ(high_got_lock, 0u);

    sem_post(&p_release);
    KASSERT_EQ(thread_join(lo, NULL, FOREVER), TS_OK);
    KASSERT_EQ(thread_join(hi, NULL, FOREVER), TS_OK);
    KASSERT_EQ(high_got_lock, 1u);
    KASSERT_EQ(low_prio_after, PRIO_LOW);                       /* inheritance dropped on unlock */
    return 0;
}

static struct mutex m1, m2;
static struct semaphore a_locked, b_locked, go_a;
static volatile uint32_t a_prio_after;

static void chain_a(void *arg)
{
    (void)arg;
    mutex_lock(&m1, FOREVER);
    sem_post(&a_locked);
    sem_wait(&go_a, FOREVER);
    mutex_unlock(&m1);
    a_prio_after = thread_current()->prio;
}

static void chain_b(void *arg)
{
    (void)arg;
    mutex_lock(&m2, FOREVER);
    sem_post(&b_locked);
    mutex_lock(&m1, FOREVER);                                   /* blocks: A owns it */
    mutex_unlock(&m1);
    mutex_unlock(&m2);
}

static void chain_c(void *arg)
{
    (void)arg;
    mutex_lock(&m2, FOREVER);                                   /* blocks: B owns it */
    mutex_unlock(&m2);
}

KTEST(priority_inheritance_chain)
{
    mutex_init(&m1);
    mutex_init(&m2);
    sem_init(&a_locked, 0);
    sem_init(&b_locked, 0);
    sem_init(&go_a, 0);
    a_prio_after = 99;
    KASSERT_EQ(thread_set_priority(thread_current(), 5), TS_OK);   /* between B (3) and C (6) */

    struct thread *a = thread_create("chain-a", chain_a, NULL, 1, 0, 0);
    KASSERT(a != NULL);
    KASSERT_EQ(sem_wait(&a_locked, ms_to_ticks(500)), TS_OK);

    struct thread *b = thread_create("chain-b", chain_b, NULL, 3, 0, 0);
    KASSERT(b != NULL);
    KASSERT_EQ(sem_wait(&b_locked, ms_to_ticks(500)), TS_OK);
    thread_sleep(1);                                            /* B now waits for m1 and lends 3 to A */
    KASSERT_EQ(a->prio, 3u);

    struct thread *c = thread_create("chain-c", chain_c, NULL, 6, 0, 0);   /* runs at once, blocks on m2 */
    KASSERT(c != NULL);
    KASSERT_EQ(b->prio, 6u);                                    /* C lends 6 to B... */
    KASSERT_EQ(a->prio, 6u);                                    /* ...and B passes it on to A */

    sem_post(&go_a);
    KASSERT_EQ(thread_join(a, NULL, FOREVER), TS_OK);
    KASSERT_EQ(thread_join(b, NULL, FOREVER), TS_OK);
    KASSERT_EQ(thread_join(c, NULL, FOREVER), TS_OK);
    KASSERT_EQ(a_prio_after, 1u);                               /* back to A's own priority */
    KASSERT_EQ(thread_set_priority(thread_current(), PRIO_NORMAL), TS_OK);
    return 0;
}

static void hi_timed_fn(void *arg) { other_rc = mutex_lock(&pm, 3); (void)arg; }

KTEST(mutex_timeout_drops_inheritance)
{
    pi_setup();
    other_rc = 99;
    struct thread *lo = thread_create("pi-low", pi_low_fn, NULL, PRIO_LOW, 0, 0);
    KASSERT(lo != NULL);
    KASSERT_EQ(sem_wait(&p_locked, ms_to_ticks(500)), TS_OK);

    struct thread *hi = thread_create("hi-timed", hi_timed_fn, NULL, PRIO_HIGH, 0, 0);
    KASSERT(hi != NULL);
    KASSERT_EQ(lo->prio, PRIO_HIGH);                            /* lent while hi waits */

    thread_sleep(6);                                            /* hi gives up after 3 ticks */
    KASSERT_EQ(other_rc, TS_ETIMEDOUT);
    KASSERT_EQ(lo->prio, PRIO_LOW);                             /* ...and the loan is withdrawn */

    sem_post(&p_release);
    KASSERT_EQ(thread_join(lo, NULL, FOREVER), TS_OK);
    KASSERT_EQ(thread_join(hi, NULL, FOREVER), TS_OK);
    return 0;
}

/* ------------------------------------------------------------------ */
/* semaphore                                                           */
/* ------------------------------------------------------------------ */
static struct semaphore ping, pong;
static volatile uint32_t pp_count;

static void pong_fn(void *arg)
{
    (void)arg;
    for (int i = 0; i < 10; i++) {
        sem_wait(&ping, FOREVER);
        pp_count++;
        sem_post(&pong);
    }
}

KTEST(sem_ping_pong)
{
    sem_init(&ping, 0);
    sem_init(&pong, 0);
    pp_count = 0;
    struct thread *t = thread_create("pong", pong_fn, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(t != NULL);
    for (uint32_t i = 0; i < 10; i++) {
        sem_post(&ping);
        KASSERT_EQ(sem_wait(&pong, ms_to_ticks(500)), TS_OK);
        KASSERT_EQ(pp_count, i + 1);
    }
    KASSERT_EQ(thread_join(t, NULL, FOREVER), TS_OK);
    return 0;
}

KTEST(sem_timeouts_and_counting)
{
    struct semaphore s;
    sem_init(&s, 0);
    KASSERT_EQ(sem_trywait(&s), TS_ETIMEDOUT);

    tick_t t0 = tick_now();
    KASSERT_EQ(sem_wait(&s, 3), TS_ETIMEDOUT);
    tick_t dt = tick_now() - t0;
    KASSERT(dt >= 3 && dt <= 4);

    sem_post(&s);
    sem_post(&s);
    KASSERT_EQ(sem_count(&s), 2u);
    KASSERT_EQ(sem_wait(&s, NO_WAIT), TS_OK);
    KASSERT_EQ(sem_wait(&s, FOREVER), TS_OK);
    KASSERT_EQ(sem_count(&s), 0u);
    return 0;
}

static struct semaphore ws;
static volatile uint32_t wake_order[3], wake_n;

static void ws_fn(void *arg)
{
    (void)arg;
    sem_wait(&ws, FOREVER);
    uint32_t f = critical_enter();
    if (wake_n < 3) wake_order[wake_n] = thread_current()->base_prio;
    wake_n++;
    critical_exit(f);
}

KTEST(sem_wakes_by_priority)
{
    static const uint8_t prios[3] = { 2, 6, 4 };
    struct thread *t[3];

    sem_init(&ws, 0);
    wake_n = 0;
    KASSERT_EQ(thread_set_priority(thread_current(), PRIO_MAX), TS_OK);
    for (int i = 0; i < 3; i++) {                  /* arrival order 2, 6, 4 */
        t[i] = thread_create("ws", ws_fn, NULL, prios[i], 0, 0);
        KASSERT(t[i] != NULL);
        thread_sleep(1);                           /* it runs and blocks */
    }
    for (int i = 0; i < 3; i++) {                  /* one at a time: FIFO would give 2, 6, 4 */
        sem_post(&ws);
        thread_sleep(1);
    }
    KASSERT_EQ(thread_set_priority(thread_current(), PRIO_NORMAL), TS_OK);
    KASSERT_EQ(wake_n, 3u);
    KASSERT_EQ(wake_order[0], 6u);
    KASSERT_EQ(wake_order[1], 4u);
    KASSERT_EQ(wake_order[2], 2u);
    for (int i = 0; i < 3; i++) thread_join(t[i], NULL, FOREVER);
    return 0;
}

/* ------------------------------------------------------------------ */
/* queue                                                               */
/* ------------------------------------------------------------------ */
static struct queue q;
static uint32_t qbuf[4];
static volatile uint32_t q_sum, q_bad;

static void prod_fn(void *arg)
{
    (void)arg;
    for (uint32_t i = 0; i < 30; i++) queue_send(&q, &i, FOREVER);
}

static void cons_fn(void *arg)
{
    (void)arg;
    uint32_t v, expect = 0;
    for (int i = 0; i < 30; i++) {
        if (queue_recv(&q, &v, FOREVER) != TS_OK) { q_bad++; continue; }
        if (v != expect++) q_bad++;
        q_sum += v;
    }
}

KTEST(queue_producer_consumer)
{
    queue_init(&q, qbuf, sizeof(uint32_t), 4);
    q_sum = q_bad = 0;
    struct thread *p = thread_create("prod", prod_fn, NULL, PRIO_NORMAL, 0, 0);
    struct thread *c = thread_create("cons", cons_fn, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(p && c);
    KASSERT_EQ(thread_join(p, NULL, FOREVER), TS_OK);
    KASSERT_EQ(thread_join(c, NULL, FOREVER), TS_OK);
    KASSERT_EQ(q_bad, 0u);                         /* FIFO order, nothing lost */
    KASSERT_EQ(q_sum, 435u);                       /* 0 + 1 + ... + 29 */
    KASSERT_EQ(queue_count(&q), 0u);
    return 0;
}

KTEST(queue_timeouts)
{
    uint32_t v = 0;
    queue_init(&q, qbuf, sizeof(uint32_t), 4);

    KASSERT_EQ(queue_recv(&q, &v, NO_WAIT), TS_ETIMEDOUT);
    tick_t t0 = tick_now();
    KASSERT_EQ(queue_recv(&q, &v, 2), TS_ETIMEDOUT);
    KASSERT((tick_now() - t0) >= 2);

    for (uint32_t i = 0; i < 4; i++) KASSERT_EQ(queue_send(&q, &i, NO_WAIT), TS_OK);
    KASSERT_EQ(queue_count(&q), 4u);
    KASSERT_EQ(queue_send(&q, &v, NO_WAIT), TS_ETIMEDOUT);
    KASSERT_EQ(queue_send(&q, &v, 2), TS_ETIMEDOUT);

    for (uint32_t i = 0; i < 4; i++) {
        KASSERT_EQ(queue_recv(&q, &v, NO_WAIT), TS_OK);
        KASSERT_EQ(v, i);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* event flags                                                         */
/* ------------------------------------------------------------------ */
static struct event ev;
static uint32_t ev_got;
static volatile int ev_rc;

static void ev_waiter(void *arg)
{
    (void)arg;
    ev_rc = event_wait(&ev, 0x3, EVENT_ALL | EVENT_CLEAR, &ev_got, FOREVER);
}

KTEST(event_flags)
{
    uint32_t got = 0;
    event_init(&ev);
    ev_rc = 99;
    ev_got = 0;

    struct thread *t = thread_create("ev", ev_waiter, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(t != NULL);
    thread_sleep(1);                               /* waiter blocks */
    event_set(&ev, 0x1);
    thread_sleep(1);
    KASSERT_EQ(ev_rc, 99);                         /* ALL: still waiting for bit 1 */
    event_set(&ev, 0x2);
    KASSERT_EQ(thread_join(t, NULL, FOREVER), TS_OK);
    KASSERT_EQ(ev_rc, TS_OK);
    KASSERT_EQ(ev_got, 0x3u);
    KASSERT_EQ(ev.flags, 0u);                      /* EVENT_CLEAR consumed them */

    event_set(&ev, 0x10);
    KASSERT_EQ(event_wait(&ev, 0x30, EVENT_ANY, &got, NO_WAIT), TS_OK);
    KASSERT_EQ(got, 0x10u);
    KASSERT_EQ(ev.flags, 0x10u);                   /* no CLEAR: still set */
    event_clear(&ev, 0x10);
    KASSERT_EQ(event_wait(&ev, 0x30, EVENT_ANY, &got, NO_WAIT), TS_ETIMEDOUT);
    tick_t t0 = tick_now();
    KASSERT_EQ(event_wait(&ev, 0x30, EVENT_ANY, &got, 2), TS_ETIMEDOUT);
    KASSERT((tick_now() - t0) >= 2);
    return 0;
}

/* ------------------------------------------------------------------ */
/* completion signalled from interrupt context                         */
/* ------------------------------------------------------------------ */
static struct completion comp;
static volatile uint32_t cb_in_isr;

static void cb_complete(void *arg)
{
    (void)arg;
    cb_in_isr = in_isr() ? 1 : 0;
    complete(&comp);
}

KTEST(completion_from_timer_isr)
{
    struct ktimer tm;
    completion_init(&comp);
    ktimer_init(&tm, cb_complete, NULL);
    cb_in_isr = 0;

    tick_t t0 = tick_now();                         /* before the timer starts, so no tick can slip between */
    ktimer_start(&tm, 3, 0);
    KASSERT_EQ(wait_for_completion(&comp, ms_to_ticks(1000)), TS_OK);
    tick_t dt = tick_now() - t0;
    KASSERT(dt >= 3 && dt <= 4);
    KASSERT_EQ(cb_in_isr, 1u);

    KASSERT_EQ(wait_for_completion(&comp, NO_WAIT), TS_OK);     /* stays done */
    completion_reinit(&comp);
    KASSERT_EQ(wait_for_completion(&comp, NO_WAIT), TS_ETIMEDOUT);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(mutex_mutual_exclusion), KCASE(mutex_errors),
    KCASE(priority_inheritance_basic), KCASE(priority_inheritance_chain),
    KCASE(mutex_timeout_drops_inheritance),
    KCASE(sem_ping_pong), KCASE(sem_timeouts_and_counting), KCASE(sem_wakes_by_priority),
    KCASE(queue_producer_consumer), KCASE(queue_timeouts),
    KCASE(event_flags), KCASE(completion_from_timer_isr),
};
KTEST_MAIN(cases)
