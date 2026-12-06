/* kernel/thread.c : thread creation, exit, join, priorities */
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/mem.h>
#include <tsos/kernel.h>
#include <tsos/klib.h>
#include <tsos/trace.h>
#include "internal.h"

static struct thread pool[CONFIG_MAX_THREADS];

struct thread *thread_current(void) { return g_current; }

struct thread *thread_create(const char *name, thread_fn fn, void *arg,
                             uint8_t prio, uint32_t stack_bytes, uint32_t flags)
{
    if (!fn || prio >= CONFIG_PRIO_LEVELS) return NULL;
    if (stack_bytes == 0) stack_bytes = CONFIG_DEFAULT_STACK;
    if (stack_bytes < 512) stack_bytes = 512;
    stack_bytes = ALIGN_UP(stack_bytes, 16);

    struct thread *t = NULL;
    uint32_t f = critical_enter();
    for (unsigned i = 0; i < CONFIG_MAX_THREADS; i++) {
        if (pool[i].state == T_UNUSED) {
            t = &pool[i];
            memset(t, 0, sizeof(*t));
            t->id = (uint8_t)i;
            t->state = T_BLOCKED;              /* reserved while it is being built */
            break;
        }
    }
    critical_exit(f);
    if (!t) return NULL;

    uint32_t *stack = (uint32_t *)kmalloc(stack_bytes);
    if (!stack) { t->state = T_UNUSED; return NULL; }
    for (uint32_t i = 0; i < stack_bytes / 4; i++) stack[i] = CONFIG_STACK_FILL;
    stack[0] = CONFIG_STACK_CANARY;
    uintptr_t top = ALIGN_DOWN((uintptr_t)stack + stack_bytes, 16);

    t->name       = name ? name : "?";
    t->prio       = prio;
    t->base_prio  = prio;
    t->flags      = flags;
    t->stack_base = stack;
    t->stack_size = stack_bytes;
    t->entry      = fn;
    t->arg        = arg;
    node_init(&t->sched_node);
    node_init(&t->sleep_node);
    list_init(&t->owned_mutexes);
    waitq_init(&t->joiners);
    t->sp = arch_init_frame((void *)top, fn, arg);

    f = critical_enter();
    sched_make_ready(t);
    critical_exit(f);
    sched_preempt_point();
    return t;
}

static void reap(struct thread *t)
{
    kfree(t->stack_base);
    t->stack_base = NULL;
    t->state = T_UNUSED;
}

void thread_exit(int code)
{
    arch_irq_disable();
    struct thread *t = g_current;

    t->exit_code = code;
    mutex_release_all(t);                      /* never leave a mutex owned by a dead thread */
    t->state = T_ZOMBIE;
    waitq_wake_all(&t->joiners, TS_OK);
    arch_yield();                              /* never returns: the scheduler does not requeue zombies */
    for (;;) arch_wfi();
}

int thread_join(struct thread *t, int *code, tick_t timeout)
{
    if (!t || t == g_current || (t->flags & THREAD_DETACHED)) return TS_EINVAL;

    uint32_t f = critical_enter();
    int rc = TS_OK;
    while (t->state != T_ZOMBIE) {
        if (t->state == T_UNUSED) { rc = TS_EINVAL; goto out; }   /* someone else already reaped it */
        if (timeout == NO_WAIT)   { rc = TS_ETIMEDOUT; goto out; }
        rc = waitq_wait(&t->joiners, timeout);
        if (rc != TS_OK) goto out;
    }
    if (code) *code = t->exit_code;
    reap(t);
out:
    critical_exit(f);
    return rc;
}

/* called by the idle thread */
void thread_reap_detached(void)
{
    for (unsigned i = 0; i < CONFIG_MAX_THREADS; i++) {
        uint32_t f = critical_enter();
        if (pool[i].state == T_ZOMBIE && (pool[i].flags & THREAD_DETACHED)) reap(&pool[i]);
        critical_exit(f);
    }
}

int thread_set_priority(struct thread *t, uint8_t prio)
{
    if (!t || prio >= CONFIG_PRIO_LEVELS) return TS_EINVAL;
    uint32_t f = critical_enter();
    t->base_prio = prio;
    mutex_prio_recompute(t);                   /* effective = max(base, inherited) */
    sched_reeval();
    critical_exit(f);
    sched_preempt_point();
    return TS_OK;
}

const char *thread_state_name(uint8_t state)
{
    switch (state) {
    case T_UNUSED:   return "unused";
    case T_READY:    return "ready";
    case T_RUNNING:  return "running";
    case T_BLOCKED:  return "blocked";
    case T_SLEEPING: return "sleeping";
    case T_ZOMBIE:   return "zombie";
    default:         return "?";
    }
}

uint32_t thread_stack_unused(const struct thread *t)
{
    if (!t->stack_base) return 0;
    uint32_t words = t->stack_size / 4, i = 1;
    while (i < words && t->stack_base[i] == CONFIG_STACK_FILL) i++;
    return (i - 1) * 4;
}

unsigned thread_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < CONFIG_MAX_THREADS; i++)
        if (pool[i].state != T_UNUSED) n++;
    return n;
}

void thread_foreach(void (*fn)(struct thread *t, void *arg), void *arg)
{
    for (unsigned i = 0; i < CONFIG_MAX_THREADS; i++)
        if (pool[i].state != T_UNUSED) fn(&pool[i], arg);
}
