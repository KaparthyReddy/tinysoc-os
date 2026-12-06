/* tests/ktest.h : in-kernel test framework.
 * Tests run in the "main" thread, so they can block, sleep, create threads and wait for
 * interrupts. A test returns 0 on success; the KASSERT macros return 1 on failure.
 * Between tests the runner checks for leaks (heap bytes, threads, IOVA pages, pool pages),
 * heap integrity, interrupt state and the main thread's priority.
 *
 *   KTEST(my_test) { KASSERT_EQ(1 + 1, 2); return 0; }
 *   static const struct ktest_case cases[] = { KCASE(my_test) };
 *   KTEST_MAIN(cases)
 */
#ifndef KTEST_H
#define KTEST_H

#include <tsos/kernel.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/mem.h>
#include <tsos/klib.h>
#include <tsos/klog.h>
#include <tsos/trace.h>
#include <tsos/timer.h>
#include <tsos/irq.h>
#include <tsos/work.h>
#include <tsos/soc.h>

struct ktest_case { const char *name; int (*fn)(void); };

#define KTEST(name)   static int name(void)
#define KCASE(name)   { #name, name }

void ktest_fail(const char *file, int line, const char *expr);
void ktest_fail_eq(const char *file, int line, const char *expr, uint32_t got, uint32_t expected);
void ktest_run(const struct ktest_case *cases, unsigned n) __noreturn;

#define KASSERT(cond) \
    do { if (!(cond)) { ktest_fail(__FILE__, __LINE__, #cond); return 1; } } while (0)

#define KASSERT_EQ(a, b) \
    do { uint32_t _a = (uint32_t)(a), _b = (uint32_t)(b); \
         if (_a != _b) { ktest_fail_eq(__FILE__, __LINE__, #a " == " #b, _a, _b); return 1; } } while (0)

#define KTEST_MAIN(cases) \
    void app_main(void *arg) { (void)arg; ktest_run(cases, ARRAY_SIZE(cases)); }

/* Poll `cond` once per tick for up to `ticks` ticks; evaluates to 1 when it became true. */
#define WAIT_UNTIL(cond, ticks) \
    ({ tick_t _t0 = tick_now(); \
       while (!(cond) && (tick_now() - _t0) < (tick_t)(ticks)) thread_sleep(1); \
       (cond) ? 1 : 0; })

/* Consume CPU time, counted in ticks during which THIS thread was actually running. */
static inline void burn_cpu_ticks(tick_t n)
{
    volatile uint32_t *rt = &thread_current()->run_ticks;
    uint32_t start = *rt;
    while ((*rt - start) < n) __asm__ volatile ("nop");
}

#endif /* KTEST_H */
