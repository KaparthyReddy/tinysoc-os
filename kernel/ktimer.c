/* kernel/ktimer.c : software timers, processed from the tick interrupt.
 * Callbacks run in interrupt context: they must be short and must not block. */
#include <tsos/timer.h>
#include <tsos/sync.h>
#include <tsos/sched.h>

static struct list timer_list = { { &timer_list.head, &timer_list.head } };

void ktimer_init(struct ktimer *t, void (*fn)(void *), void *arg)
{
    node_init(&t->node);
    t->expires = 0;
    t->period = 0;
    t->fn = fn;
    t->arg = arg;
    t->active = false;
}

void ktimer_start(struct ktimer *t, tick_t delay, tick_t period)
{
    uint32_t f = critical_enter();
    if (t->active) list_del(&t->node);
    t->expires = tick_now() + delay;
    t->period = period;
    t->active = true;
    list_add_tail(&timer_list, &t->node);
    critical_exit(f);
}

void ktimer_stop(struct ktimer *t)
{
    uint32_t f = critical_enter();
    if (t->active) {
        list_del(&t->node);
        t->active = false;
    }
    critical_exit(f);
}

void ktimer_run(void)
{
    tick_t now = tick_now();
    bool again;

    do {
        again = false;
        struct list_node *n;
        list_for_each(n, &timer_list) {
            struct ktimer *t = list_entry(n, struct ktimer, node);
            if ((int32_t)(now - t->expires) < 0) continue;

            void (*fn)(void *) = t->fn;
            void *arg = t->arg;
            if (t->period) {
                t->expires += t->period;
                if ((int32_t)(now - t->expires) >= 0) t->expires = now + t->period;   /* skip missed periods */
            } else {
                list_del(&t->node);
                t->active = false;
            }
            fn(arg);
            again = true;                      /* the callback may have changed the list: rescan */
            break;
        }
    } while (again);
}
