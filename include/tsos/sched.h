/* include/tsos/sched.h : threads and the scheduler */
#ifndef TSOS_SCHED_H
#define TSOS_SCHED_H

#include <tsos/types.h>
#include <tsos/config.h>
#include <tsos/list.h>
#include <tsos/arch.h>

#define PRIO_IDLE    0
#define PRIO_LOW     2
#define PRIO_NORMAL  4
#define PRIO_HIGH    6
#define PRIO_MAX     (CONFIG_PRIO_LEVELS - 1)

#define THREAD_DETACHED  0x1u      /* resources are reclaimed automatically at exit */

enum thread_state { T_UNUSED = 0, T_READY, T_RUNNING, T_BLOCKED, T_SLEEPING, T_ZOMBIE };

struct waitq { struct list head; };
struct mutex;

typedef void (*thread_fn)(void *arg);

struct thread {
    struct trap_frame *sp;            /* saved context while not running */
    uint8_t    id;
    uint8_t    prio;                  /* effective priority (includes inheritance) */
    uint8_t    base_prio;
    uint8_t    state;
    uint32_t   flags;
    const char *name;

    struct list_node sched_node;      /* ready queue OR wait queue (never both) */
    struct list_node sleep_node;      /* global sleep list (sleep() and timed waits) */
    bool       in_sleep_list;
    tick_t     wake_tick;

    struct waitq *waiting_on;
    struct mutex *blocked_mutex;
    struct list   owned_mutexes;
    int        wait_result;
    uint32_t   wait_mask;             /* event-flag wait parameters */
    uint32_t   wait_mode;

    uint32_t  *stack_base;
    uint32_t   stack_size;
    uint32_t   slice_left;
    uint32_t   run_ticks;
    uint32_t   switches;

    thread_fn  entry;
    void      *arg;
    int        exit_code;
    struct waitq joiners;
};

extern struct thread *g_current;

/* ---- lifecycle ---- */
void sched_init(void);
void sched_start(void) __noreturn;
struct thread *thread_create(const char *name, thread_fn fn, void *arg,
                             uint8_t prio, uint32_t stack_bytes, uint32_t flags);
struct thread *thread_current(void);
void thread_yield(void);
void thread_sleep(tick_t ticks);
void thread_exit(int code) __noreturn;
int  thread_join(struct thread *t, int *code, tick_t timeout);
int  thread_set_priority(struct thread *t, uint8_t prio);   /* base priority */
const char *thread_state_name(uint8_t state);
uint32_t thread_stack_unused(const struct thread *t);       /* bytes never touched */
unsigned thread_count(void);
void thread_foreach(void (*fn)(struct thread *t, void *arg), void *arg);

/* ---- time ---- */
tick_t   tick_now(void);
tick_t   ms_to_ticks(uint32_t ms);
uint32_t ticks_to_ms(tick_t ticks);

/* ---- context ---- */
bool in_isr(void);
bool sched_running(void);

/* ---- used by the synchronisation primitives and drivers ---- */
void sched_make_ready(struct thread *t);        /* irqs must be off */
void sched_requeue(struct thread *t);           /* priority of a READY thread changed */
void sched_reeval(void);                        /* current priority dropped: preempt if needed */
void sched_request_resched(bool preempt);
void sched_preempt_point(void);                 /* yield now if a reschedule is pending */
void sleep_insert(struct thread *t, tick_t wake_tick);
void sleep_remove(struct thread *t);
void sched_tick(void);                          /* called from the timer interrupt */

#endif /* TSOS_SCHED_H */
