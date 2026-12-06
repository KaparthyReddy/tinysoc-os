/* kernel/mutex.c : mutex with transitive priority inheritance.
 *
 * Owner tracking lets a waiter lend its priority to the owner, and onward along a chain
 * (owner blocked on another mutex -> that mutex's owner, ...). When a mutex is released or a
 * waiter leaves, the owner's priority is recomputed from its base priority and the highest
 * waiter of every mutex it still holds. Unlock hands the mutex directly to the highest-priority
 * waiter. */
#include <tsos/sync.h>
#include <tsos/kernel.h>
#include "internal.h"

void mutex_init(struct mutex *m)
{
    waitq_init(&m->wq);
    m->owner = NULL;
    node_init(&m->owned_node);
}

static void take(struct mutex *m, struct thread *t)
{
    m->owner = t;
    list_add_tail(&t->owned_mutexes, &m->owned_node);
}

static void apply_prio(struct thread *t, uint8_t p)
{
    if (t->prio == p) return;
    t->prio = p;
    if (t->state == T_READY)        sched_requeue(t);
    else if (t->state == T_BLOCKED) waitq_reposition(t);
}

/* a thread of priority p waits for m: lend p along the chain of owners */
static void pi_boost(struct mutex *m, uint8_t p)
{
    for (unsigned depth = 0; m && depth < CONFIG_MAX_THREADS; depth++) {
        struct thread *o = m->owner;
        if (!o || o->prio >= p) return;
        apply_prio(o, p);
        m = o->blocked_mutex;
    }
}

static void pi_recompute(struct thread *t, unsigned depth)
{
    uint8_t p = t->base_prio;
    struct list_node *n;

    list_for_each(n, &t->owned_mutexes) {
        struct mutex *m = list_entry(n, struct mutex, owned_node);
        struct list_node *w = list_first(&m->wq.head);          /* highest-priority waiter */
        if (w) {
            struct thread *wt = list_entry(w, struct thread, sched_node);
            if (wt->prio > p) p = wt->prio;
        }
    }
    if (p != t->prio) {
        apply_prio(t, p);
        struct mutex *bm = t->blocked_mutex;
        if (bm && bm->owner && depth < CONFIG_MAX_THREADS) pi_recompute(bm->owner, depth + 1);
    }
}

int mutex_lock(struct mutex *m, tick_t timeout)
{
    struct thread *cur = g_current;
    uint32_t f = critical_enter();

    if (!m->owner) {
        take(m, cur);
        critical_exit(f);
        return TS_OK;
    }
    if (m->owner == cur) { critical_exit(f); return TS_EDEADLK; }
    if (timeout == NO_WAIT) { critical_exit(f); return TS_ETIMEDOUT; }

    cur->blocked_mutex = m;
    pi_boost(m, cur->prio);
    int rc = waitq_wait(&m->wq, timeout);      /* on TS_OK the unlocker already made us the owner */
    cur->blocked_mutex = NULL;
    critical_exit(f);
    sched_preempt_point();
    return rc;
}

int mutex_trylock(struct mutex *m)
{
    uint32_t f = critical_enter();
    int rc = TS_EBUSY;
    if (!m->owner) { take(m, g_current); rc = TS_OK; }
    critical_exit(f);
    return rc;
}

static void do_unlock(struct mutex *m)
{
    struct thread *old = m->owner;

    list_del(&m->owned_node);
    m->owner = NULL;

    struct thread *w = waitq_wake_one(&m->wq, TS_OK);
    if (w) {
        w->blocked_mutex = NULL;
        take(m, w);
        pi_recompute(w, 0);                    /* the new owner inherits from the remaining waiters */
    }
    pi_recompute(old, 0);                      /* the old owner drops any inherited priority */
    sched_reeval();
}

int mutex_unlock(struct mutex *m)
{
    uint32_t f = critical_enter();
    if (m->owner != g_current) { critical_exit(f); return TS_EPERM; }
    do_unlock(m);
    critical_exit(f);
    sched_preempt_point();
    return TS_OK;
}

/* ---- internal hooks ---- */
void mutex_waiter_gone(struct mutex *m)
{
    if (m->owner) pi_recompute(m->owner, 0);
}

void mutex_release_all(struct thread *t)
{
    struct list_node *n;
    while ((n = list_first(&t->owned_mutexes)) != NULL)
        do_unlock(list_entry(n, struct mutex, owned_node));
}

void mutex_prio_recompute(struct thread *t)
{
    pi_recompute(t, 0);
}
