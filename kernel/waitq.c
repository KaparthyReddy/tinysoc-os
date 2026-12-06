/* kernel/waitq.c : the one blocking primitive.
 * A waiter sits on the queue in priority order (FIFO within a priority) and, when the wait has
 * a timeout, also on the global sleep list. Whoever wakes it removes both. */
#include <tsos/sync.h>
#include <tsos/kernel.h>
#include <tsos/trace.h>

void waitq_init(struct waitq *wq)        { list_init(&wq->head); }
bool waitq_empty(const struct waitq *wq) { return list_empty(&wq->head); }

static void waitq_insert(struct waitq *wq, struct thread *t)
{
    struct list_node *pos;
    list_for_each(pos, &wq->head) {
        struct thread *o = list_entry(pos, struct thread, sched_node);
        if (o->prio < t->prio) {
            list_insert_after(pos->prev, &t->sched_node);         /* before the first lower priority */
            return;
        }
    }
    list_add_tail(&wq->head, &t->sched_node);
}

int waitq_wait(struct waitq *wq, tick_t timeout)
{
    struct thread *cur = g_current;

    BUG_ON(in_isr() || !sched_running());

    cur->state = T_BLOCKED;
    cur->wait_result = TS_OK;
    cur->waiting_on = wq;
    waitq_insert(wq, cur);
    if (timeout != TICKS_FOREVER) sleep_insert(cur, tick_now() + timeout);
    trace_event(TR_BLOCK, cur->id, 0);

    arch_yield();                              /* back here once woken; interrupt state is restored by the trap */
    return cur->wait_result;
}

struct thread *waitq_wake_one(struct waitq *wq, int result)
{
    struct list_node *n = list_first(&wq->head);
    if (!n) return NULL;

    struct thread *t = list_entry(n, struct thread, sched_node);
    list_del(&t->sched_node);
    t->waiting_on = NULL;
    sleep_remove(t);
    t->wait_result = result;
    sched_make_ready(t);
    return t;
}

unsigned waitq_wake_all(struct waitq *wq, int result)
{
    unsigned n = 0;
    while (waitq_wake_one(wq, result)) n++;
    return n;
}

void waitq_reposition(struct thread *t)
{
    struct waitq *wq = t->waiting_on;
    if (!wq) return;
    list_del(&t->sched_node);
    waitq_insert(wq, t);
}
