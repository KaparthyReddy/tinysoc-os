/* include/tsos/sync.h : wait queues, mutex (priority inheritance), semaphore, queue, event, completion */
#ifndef TSOS_SYNC_H
#define TSOS_SYNC_H

#include <tsos/sched.h>

/* ---- critical sections: mask interrupts (single hart) ---- */
static inline uint32_t critical_enter(void)          { return arch_irq_save(); }
static inline void     critical_exit(uint32_t flags) { arch_irq_restore(flags); }

/* ---- wait queue: the one blocking primitive everything else is built on ---- */
void     waitq_init(struct waitq *wq);
bool     waitq_empty(const struct waitq *wq);
/* Block the current thread (priority-ordered, FIFO within a priority). The CALLER must have
 * interrupts disabled (critical_enter). Returns TS_OK when woken, TS_ETIMEDOUT on timeout. */
int      waitq_wait(struct waitq *wq, tick_t timeout);
struct thread *waitq_wake_one(struct waitq *wq, int result);
unsigned waitq_wake_all(struct waitq *wq, int result);
void     waitq_reposition(struct thread *t);      /* a waiter's priority changed */

/* ---- mutex: owner tracking + priority inheritance (transitive) ---- */
struct mutex {
    struct waitq     wq;
    struct thread   *owner;
    struct list_node owned_node;
};
void mutex_init(struct mutex *m);
int  mutex_lock(struct mutex *m, tick_t timeout);   /* TS_EDEADLK if already owned by the caller */
int  mutex_trylock(struct mutex *m);
int  mutex_unlock(struct mutex *m);                 /* TS_EPERM if the caller is not the owner */

/* ---- counting semaphore (post is safe from interrupt context) ---- */
struct semaphore { int32_t count; struct waitq wq; };
void    sem_init(struct semaphore *s, int32_t initial);
int     sem_wait(struct semaphore *s, tick_t timeout);
int     sem_trywait(struct semaphore *s);
void    sem_post(struct semaphore *s);
int32_t sem_count(const struct semaphore *s);

/* ---- bounded message queue (fixed-size items; NO_WAIT variants are interrupt-safe) ---- */
struct queue {
    uint8_t *buf;
    uint32_t item_size, capacity, head, tail, count;
    struct waitq send_wq, recv_wq;
};
void     queue_init(struct queue *q, void *storage, uint32_t item_size, uint32_t capacity);
int      queue_send(struct queue *q, const void *item, tick_t timeout);
int      queue_recv(struct queue *q, void *item, tick_t timeout);
uint32_t queue_count(const struct queue *q);

/* ---- event flags ---- */
#define EVENT_ANY    0u      /* wake when any bit of the mask is set */
#define EVENT_ALL    1u      /* wake when all bits of the mask are set */
#define EVENT_CLEAR  2u      /* clear the matched bits when the wait succeeds */
struct event { uint32_t flags; struct waitq wq; };
void event_init(struct event *e);
void event_set(struct event *e, uint32_t mask);
void event_clear(struct event *e, uint32_t mask);
int  event_wait(struct event *e, uint32_t mask, uint32_t mode, uint32_t *got, tick_t timeout);

/* ---- completion (one-shot "done" signal; complete() is interrupt-safe) ---- */
struct completion { uint32_t done; struct waitq wq; };
void completion_init(struct completion *c);
void completion_reinit(struct completion *c);
void complete(struct completion *c);
int  wait_for_completion(struct completion *c, tick_t timeout);

#endif /* TSOS_SYNC_H */
