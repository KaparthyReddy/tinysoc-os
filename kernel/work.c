/* kernel/work.c : deferred work. Interrupt handlers do the minimum and schedule a work item;
 * a kernel worker thread runs it later in thread context, where it may block. */
#include <tsos/work.h>
#include <tsos/sync.h>
#include <tsos/sched.h>
#include <tsos/klib.h>

static struct list work_list = { { &work_list.head, &work_list.head } };
static struct semaphore work_sem;
static volatile uint32_t executed;

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        sem_wait(&work_sem, TICKS_FOREVER);

        struct work *w = NULL;
        uint32_t f = critical_enter();
        struct list_node *n = list_first(&work_list);
        if (n) {
            w = list_entry(n, struct work, node);
            list_del(&w->node);
            w->pending = false;               /* may be scheduled again while it runs */
        }
        critical_exit(f);

        if (w) {
            w->fn(w);
            executed++;
        }
    }
}

void workqueue_init(void)
{
    sem_init(&work_sem, 0);
    thread_create("kworker", worker, NULL, PRIO_HIGH, 1024, THREAD_DETACHED);
}

void work_init(struct work *w, void (*fn)(struct work *w))
{
    node_init(&w->node);
    w->fn = fn;
    w->pending = false;
}

bool work_schedule(struct work *w)
{
    uint32_t f = critical_enter();
    if (w->pending) { critical_exit(f); return false; }
    w->pending = true;
    list_add_tail(&work_list, &w->node);
    sem_post(&work_sem);
    critical_exit(f);
    sched_preempt_point();
    return true;
}

uint32_t work_executed(void) { return executed; }
