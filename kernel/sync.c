/* kernel/sync.c : semaphore, message queue, event flags, completion. All are thin layers over
 * waitq; every operation runs in a critical section. */
#include <tsos/sync.h>
#include <tsos/klib.h>

/* time left of a finite timeout that started at `start` */
static tick_t remaining(tick_t timeout, tick_t start)
{
    if (timeout == TICKS_FOREVER) return TICKS_FOREVER;
    tick_t used = tick_now() - start;
    return (used >= timeout) ? 0 : (timeout - used);
}

/* ------------------------------------------------------------------ */
/* semaphore: sem_post hands the token straight to the first waiter    */
/* ------------------------------------------------------------------ */
void sem_init(struct semaphore *s, int32_t initial)
{
    s->count = initial;
    waitq_init(&s->wq);
}

int sem_wait(struct semaphore *s, tick_t timeout)
{
    uint32_t f = critical_enter();
    int rc = TS_OK;

    if (s->count > 0)            s->count--;
    else if (timeout == NO_WAIT) rc = TS_ETIMEDOUT;
    else                         rc = waitq_wait(&s->wq, timeout);

    critical_exit(f);
    return rc;
}

int sem_trywait(struct semaphore *s) { return sem_wait(s, NO_WAIT); }

void sem_post(struct semaphore *s)
{
    uint32_t f = critical_enter();
    if (!waitq_wake_one(&s->wq, TS_OK)) s->count++;
    critical_exit(f);
    sched_preempt_point();                     /* no-op in interrupt context */
}

int32_t sem_count(const struct semaphore *s) { return s->count; }

/* ------------------------------------------------------------------ */
/* bounded queue                                                       */
/* ------------------------------------------------------------------ */
void queue_init(struct queue *q, void *storage, uint32_t item_size, uint32_t capacity)
{
    q->buf = (uint8_t *)storage;
    q->item_size = item_size;
    q->capacity = capacity;
    q->head = q->tail = q->count = 0;
    waitq_init(&q->send_wq);
    waitq_init(&q->recv_wq);
}

int queue_send(struct queue *q, const void *item, tick_t timeout)
{
    tick_t start = tick_now();
    uint32_t f = critical_enter();
    int rc = TS_OK;

    while (q->count == q->capacity) {
        if (timeout == NO_WAIT) { rc = TS_ETIMEDOUT; goto out; }
        tick_t rem = remaining(timeout, start);
        if (rem == 0 && timeout != TICKS_FOREVER) { rc = TS_ETIMEDOUT; goto out; }
        rc = waitq_wait(&q->send_wq, rem);
        if (rc != TS_OK) goto out;
    }
    memcpy(q->buf + q->tail * q->item_size, item, q->item_size);
    if (++q->tail == q->capacity) q->tail = 0;
    q->count++;
    waitq_wake_one(&q->recv_wq, TS_OK);
out:
    critical_exit(f);
    if (rc == TS_OK) sched_preempt_point();
    return rc;
}

int queue_recv(struct queue *q, void *item, tick_t timeout)
{
    tick_t start = tick_now();
    uint32_t f = critical_enter();
    int rc = TS_OK;

    while (q->count == 0) {
        if (timeout == NO_WAIT) { rc = TS_ETIMEDOUT; goto out; }
        tick_t rem = remaining(timeout, start);
        if (rem == 0 && timeout != TICKS_FOREVER) { rc = TS_ETIMEDOUT; goto out; }
        rc = waitq_wait(&q->recv_wq, rem);
        if (rc != TS_OK) goto out;
    }
    memcpy(item, q->buf + q->head * q->item_size, q->item_size);
    if (++q->head == q->capacity) q->head = 0;
    q->count--;
    waitq_wake_one(&q->send_wq, TS_OK);
out:
    critical_exit(f);
    if (rc == TS_OK) sched_preempt_point();
    return rc;
}

uint32_t queue_count(const struct queue *q) { return q->count; }

/* ------------------------------------------------------------------ */
/* event flags: set wakes every waiter, each re-checks its own condition */
/* ------------------------------------------------------------------ */
void event_init(struct event *e)
{
    e->flags = 0;
    waitq_init(&e->wq);
}

static bool ev_match(uint32_t flags, uint32_t mask, uint32_t mode)
{
    return (mode & EVENT_ALL) ? ((flags & mask) == mask) : ((flags & mask) != 0);
}

void event_set(struct event *e, uint32_t mask)
{
    uint32_t f = critical_enter();
    e->flags |= mask;
    waitq_wake_all(&e->wq, TS_OK);
    critical_exit(f);
    sched_preempt_point();
}

void event_clear(struct event *e, uint32_t mask)
{
    uint32_t f = critical_enter();
    e->flags &= ~mask;
    critical_exit(f);
}

int event_wait(struct event *e, uint32_t mask, uint32_t mode, uint32_t *got, tick_t timeout)
{
    tick_t start = tick_now();
    uint32_t f = critical_enter();
    int rc = TS_OK;

    while (!ev_match(e->flags, mask, mode)) {
        if (timeout == NO_WAIT) { rc = TS_ETIMEDOUT; goto out; }
        tick_t rem = remaining(timeout, start);
        if (rem == 0 && timeout != TICKS_FOREVER) { rc = TS_ETIMEDOUT; goto out; }
        rc = waitq_wait(&e->wq, rem);
        if (rc != TS_OK) goto out;
    }
    if (got) *got = e->flags & mask;
    if (mode & EVENT_CLEAR) e->flags &= ~mask;
out:
    critical_exit(f);
    return rc;
}

/* ------------------------------------------------------------------ */
/* completion: done stays set (wakes every waiter) until reinit        */
/* ------------------------------------------------------------------ */
void completion_init(struct completion *c)
{
    c->done = 0;
    waitq_init(&c->wq);
}

void completion_reinit(struct completion *c)
{
    uint32_t f = critical_enter();
    c->done = 0;
    critical_exit(f);
}

void complete(struct completion *c)
{
    uint32_t f = critical_enter();
    c->done = 1;
    waitq_wake_all(&c->wq, TS_OK);
    critical_exit(f);
    sched_preempt_point();
}

int wait_for_completion(struct completion *c, tick_t timeout)
{
    tick_t start = tick_now();
    uint32_t f = critical_enter();
    int rc = TS_OK;

    while (!c->done) {
        if (timeout == NO_WAIT) { rc = TS_ETIMEDOUT; goto out; }
        tick_t rem = remaining(timeout, start);
        if (rem == 0 && timeout != TICKS_FOREVER) { rc = TS_ETIMEDOUT; goto out; }
        rc = waitq_wait(&c->wq, rem);
        if (rc != TS_OK) goto out;
    }
out:
    critical_exit(f);
    return rc;
}
