# Architecture

## Boot and memory layout

The boot ROM (or the simulator) jumps to `_start` at `0x2000_0000`.

```
0x2000_0000  .text .rodata      code, constants               (loaded)
             .data              initialised data              (loaded)
             .bss               heap arena, thread table, rings, trace buffer
             .irqstack          1 KiB: boot stack, then the interrupt/trap stack
             .pagepool          IOMMU page-table pages, 4 KiB aligned
0x2001_0000  end of SRAM        the linker asserts the image fits
```

`_start` clears the register file (the SoC does not reset it), zeroes `.bss`, installs the trap vector
and calls `kernel_main()` on the IRQ stack. `kernel_main` initialises the UART (polled), heap,
scheduler, interrupt controller, tick timer, IOMMU, DMA and the workqueue, creates the `idle` and
`main` threads, switches the UART to interrupt mode and calls `sched_start()`, which restores the
first thread's frame and `mret`s into it with interrupts enabled. `main` runs the image's
`app_main()` (shell, a demo, or the test runner).

## Traps and context switching

All switching happens inside a trap. The hardware takes a trap for a timer interrupt, an external
interrupt, a software interrupt, or an `ecall` (the way a thread asks to block, sleep, yield or exit).

```
trap entry (entry.S)
  push a 144-byte struct trap_frame on the interrupted thread's stack
    [ mepc | mstatus | x1 ... x31 | padding ]
  sp = IRQ stack
  frame = kernel_trap(frame, mcause, mtval)        <-- C, interrupts masked
  sp = frame ; restore mepc, mstatus, x1..x31 ; mret
```

`kernel_trap` records the frame in the current thread, handles the cause (tick, device interrupt,
software interrupt, or `ecall`, for which it advances `mepc` past the instruction), then runs the
scheduler if a reschedule is pending and returns the frame of the thread to run. Restoring
`mstatus` before `mret` is what carries each thread's own interrupt-enable state: a thread that
blocked inside a critical section resumes inside it.

Consequences of this design:

* Thread stacks only need room for the thread's own frames plus one trap frame; interrupt handlers
  run on the IRQ stack.
* The kernel is not re-entrant (no nested interrupts). A trap while already in the kernel is a bug
  and panics.
* A new thread is started by fabricating a frame: `mepc` = entry, `a0` = argument, `ra` = a trampoline
  that calls `thread_exit(0)`, `MPIE` set so interrupts come on at `mret`.

## Execution contexts

| Context | Interrupts | May block | Notes |
|---------|-----------|-----------|-------|
| Thread | on | yes | normal code |
| Critical section (`critical_enter`) | off | no (the wait helpers expect it, see below) | protects every kernel data structure |
| Interrupt handler / tick callback | off | **no** | runs on the IRQ stack; `in_isr()` is true |
| Boot, before `sched_start` | off | no | UART output is polled |

Blocking operations enter a critical section, put the thread on a wait queue and `ecall`. The trap
switches away with interrupts logically still off for that thread, so nothing can wake it before it
is queued; when it resumes, the critical section is restored and left normally.

## Scheduler

* 8 priorities, each with a FIFO ready queue; a bitmap-style scan picks the highest non-empty level.
* A thread preempted by a higher-priority wakeup goes to the **head** of its queue; one that yields or
  uses its time slice (2 ticks) goes to the **tail**.
* `sched_make_ready` requests a preempting reschedule when the woken thread outranks the running one.
  In thread context the request is honoured at the next `sched_preempt_point()` (the end of every
  synchronisation call); in interrupt context at the end of `kernel_trap`.
* The tick (CLINT periodic compare, `SYS_CLK_HZ / CONFIG_TICK_HZ` cycles) wakes due sleepers, runs
  software timers and consumes time slices.
* The `idle` thread (priority 0) never blocks, executes `wfi`, and reclaims detached zombie threads.

## Wait queues

`waitq` is the single blocking primitive. A waiter sits on the queue in priority order (FIFO within a
priority) and, when the wait has a timeout, also on the global sleep list. Whoever wakes it
(a signaller or the tick on timeout) removes it from both and sets its result to `TS_OK` or
`TS_ETIMEDOUT`. Mutexes, semaphores, queues, event flags, completions, `thread_join` and the UART and
DMA waits are all built on it, so timeouts and priority ordering exist in exactly one place.

## Mutex and priority inheritance

A mutex records its owner and each thread records the mutexes it owns. When a thread blocks on a mutex
it lends its priority to the owner, and onward along the chain if that owner is itself blocked on
another mutex. Unlock hands the mutex directly to the highest-priority waiter, then recomputes the
old owner's priority from its base priority and the best waiter of every mutex it still holds (the
same recomputation runs when a waiter times out and when a thread exits while holding mutexes).
`tests/t_sync.c` checks the basic case, a three-thread chain, and withdrawal on timeout.

## Time

`tick_t` counts scheduler ticks and wraps; all comparisons use signed differences. `ms_to_ticks`
rounds up and never turns a non-zero wait into zero.
