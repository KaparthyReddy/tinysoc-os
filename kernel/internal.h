/* kernel/internal.h : declarations shared between kernel .c files (not part of the public API) */
#ifndef TSOS_KERNEL_INTERNAL_H
#define TSOS_KERNEL_INTERNAL_H

#include <tsos/sched.h>
#include <tsos/sync.h>

void thread_reap_detached(void);                    /* thread.c: idle thread reclaims detached zombies */

void mutex_waiter_gone(struct mutex *m);            /* mutex.c: a waiter timed out or left */
void mutex_release_all(struct thread *t);           /* mutex.c: thread is exiting */
void mutex_prio_recompute(struct thread *t);        /* mutex.c: base priority changed */

void panic_exception(const struct trap_frame *f, uint32_t cause, uint32_t tval) __noreturn;

#endif /* TSOS_KERNEL_INTERNAL_H */
