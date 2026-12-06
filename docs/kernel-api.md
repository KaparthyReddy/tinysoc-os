# Kernel API reference

Headers are under `include/tsos/`. "ISR-safe" means callable from interrupt handlers and tick callbacks.

## Threads (`sched.h`)

| Call | Notes |
|------|-------|
| `thread_create(name, fn, arg, prio, stack_bytes, flags)` | stack comes from the heap (0 = default 1 KiB, minimum 512); `THREAD_DETACHED` reclaims it automatically at exit; returns NULL when the table (16 threads) or heap is exhausted; a higher-priority thread runs immediately |
| `thread_exit(code)` | also what happens when `fn` returns (code 0); releases owned mutexes |
| `thread_join(t, &code, timeout)` | reaps the thread; `TS_EINVAL` for detached, self or unknown threads |
| `thread_yield()`, `thread_sleep(ticks)` | `thread_sleep(0)` is a yield |
| `thread_set_priority(t, prio)` | sets the base priority; the effective one is `max(base, inherited)` |
| `thread_current()`, `thread_count()`, `thread_foreach()`, `thread_state_name()`, `thread_stack_unused()` | introspection (used by the shell's `ps`) |
| `tick_now()`, `ms_to_ticks()`, `ticks_to_ms()` | time |
| `in_isr()`, `sched_running()` | context queries |

Priorities: `PRIO_IDLE 0`, `PRIO_LOW 2`, `PRIO_NORMAL 4`, `PRIO_HIGH 6`, `PRIO_MAX 7`.

## Synchronisation (`sync.h`)

Timeout arguments are in ticks: `NO_WAIT` (0), a count, or `TICKS_FOREVER`.
Blocking calls return `TS_OK` or `TS_ETIMEDOUT`.

| Object | Calls | ISR-safe |
|--------|-------|----------|
| critical section | `critical_enter()` / `critical_exit(flags)` | yes |
| mutex | `mutex_init`, `mutex_lock` (`TS_EDEADLK` if the caller owns it), `mutex_trylock` (`TS_EBUSY`), `mutex_unlock` (`TS_EPERM` if not the owner) | no |
| semaphore | `sem_init`, `sem_wait`, `sem_trywait`, `sem_post`, `sem_count` | `sem_post`, `sem_trywait` |
| message queue | `queue_init`, `queue_send`, `queue_recv`, `queue_count` (fixed-size items, FIFO) | with `NO_WAIT` |
| event flags | `event_init`, `event_set`, `event_clear`, `event_wait(ev, mask, EVENT_ANY/ALL [\| EVENT_CLEAR], &got, timeout)` | `event_set`, `event_clear` |
| completion | `completion_init`, `completion_reinit`, `complete`, `wait_for_completion` | `complete` |
| wait queue | `waitq_wait` (caller holds a critical section), `waitq_wake_one/all`, `waitq_reposition` | wake functions |

Waiters of every object are served by **priority**, then FIFO. A semaphore post hands the token
straight to the first waiter, so a later `sem_wait` cannot steal it.

## Timers and deferred work (`timer.h`, `work.h`)

* `ktimer_init/start/stop` run a callback from the tick interrupt after `delay` ticks, once or every
  `period` ticks. Callbacks run in interrupt context: keep them short, never block.
* `work_init/work_schedule`: queue a function to run later in the `kworker` thread (high priority,
  thread context, may block). `work_schedule` returns false if the item is already pending; it is ISR-safe.

## Memory (`mem.h`)

* `kmalloc`/`kzalloc`/`kfree`: 8-byte aligned, first fit with coalescing, thread- and ISR-safe,
  `heap_get_stats()`, `heap_check()` (counts structural problems, 0 means healthy).
* `page_alloc`/`page_free`: zeroed 4 KiB pages from a tiny static pool (the IOMMU driver uses two of three).
* `pool_*`: fixed-size object pools backed by caller-supplied memory.

## Interrupts (`irq.h`)

`irq_register(src, handler, arg)` (`TS_EBUSY` if the source is taken), `irq_enable/disable`,
`irq_count`, `irq_spurious`. Handlers run in interrupt context and must quiet a level-sensitive device
themselves; a source whose handler does not is disabled after repeated service and counted as spurious.

## Diagnostics (`trace.h`, `klog.h`, `kernel.h`)

* `trace_event(ev, a, b)` (ISR-safe), `trace_get(back, &entry)`, `trace_dump(n)`, `trace_clear()`.
  The kernel records switches, interrupts, blocks, wakeups and sleeps; `TR_USER` is free for you.
* `kprintf`, `pr_err/warn/info/debug`: formatted console output. From thread context with interrupts
  enabled it goes through the UART ring; from an interrupt or critical section it is written polled.
* `panic(fmt, ...)` prints the message, the running thread and the last 8 trace events, then ends
  the run with a failure code. `BUG_ON(cond)` panics when `cond` is true.
* `kernel_exit(n)` ends the run: `n == 0` reports PASS to SYSCTRL, anything else FAIL with code `n`.

## Error codes

`TS_OK 0`, `TS_ETIMEDOUT`, `TS_EINVAL`, `TS_ENOMEM`, `TS_EBUSY`, `TS_EIO`, `TS_EFAULT`, `TS_EPERM`,
`TS_EDEADLK`, `TS_ENOSPC` (negative values; `ts_strerror()` gives a string).
