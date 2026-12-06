# Testing

## Layers

1. **Kernel tests** (`tests/t_*.c`): 7 images, 64 test cases, each image booting the real kernel and
   running its tests in the `main` thread, so tests can block, sleep, create threads and wait for interrupts.
2. **Demos** (`apps/demo_*.c`): self-checking scenarios that print what happens and exit with the number
   of failures (priority inversion; DMA + IOMMU).
3. **Shell sessions** (`scripts/sessions/*.exp`): the harness types into the real UART shell.
4. **Both boot paths**: `make regress ARGS="--uart"` also loads every image over the UART through the
   boot ROM's CRC-checked loader.

## Writing a kernel test

```c
#include "ktest.h"

KTEST(my_test)
{
    struct semaphore s;
    sem_init(&s, 0);
    KASSERT_EQ(sem_wait(&s, 3), TS_ETIMEDOUT);       /* returns 1 (failure) if it does not hold */
    return 0;
}

static const struct ktest_case cases[] = { KCASE(my_test) };
KTEST_MAIN(cases)
```

Name the file `tests/t_<name>.c` and it becomes an image automatically.
Helpers: `KASSERT`, `KASSERT_EQ`, `WAIT_UNTIL(cond, ticks)`, `burn_cpu_ticks(n)`.

## The runner checks more than your assertions

Before and after every test the runner compares heap bytes in use, the number of threads, free IOVA
pages and free page-pool pages, runs `heap_check()`, and confirms that interrupts are enabled and the
main thread's priority is unchanged. A test that passes but leaks, leaves a thread behind or changes
global state **fails**, with a message naming what leaked. The runner also sleeps briefly between tests
so detached threads are reaped before the comparison.

## Shell session scripts

```
# image: shell          (default shell)
# result: PASS          (use FAIL for a test that must end in a panic)
expect tsh>             wait for this text on the console
send dma 512\n          type into the UART (escapes: \n \r \t \b \\)
expect : ok\n
```

`expect` searches the console output **after the previous match**, so scripts read in order; a mismatch
waits up to 30 million clocks and then fails the run with the pattern it was waiting for. Match the
command's *output*, not its echo: start the pattern with `\n` when the echoed command line contains
the same words. `wait <cycles>` pauses; `# ...` is a comment.

## The harness (`tb/sim_main.cpp`)

A Verilator model of the whole SoC. It decodes the UART TX pin and prints the console to stdout, drives
the UART RX pin from a script or an image (`+uart_load`), ends the run when the firmware writes the
SYSCTRL test-result register, and prints `[TB] RESULT=PASS|FAIL|TIMEOUT`. Useful plusargs:
`+vcd=<file>` waveform, `+trace=<file>` CPU retire trace (PC and instruction), `+max_cycles`, `+exp_timeout`.

## Regression runner

```bash
make regress ARGS="--seeds 3 --uart -k t_sync"
```

Runs every image (and session) in parallel, one simulation each, every one with random register/memory
initial values and its own seed. Logs are in `build/logs/`; failures print the last lines of their log.
`-k` filters by substring (`sram:`, `uart:`, `session:`, an image name).

## Debugging a failure

| Symptom | Next step |
|---------|-----------|
| `ASSERT FAILED (file:line)` | open that line; the message shows the expression and both values |
| `LEAK: ...` | the test (or the code it called) did not release what it acquired |
| `*** KERNEL PANIC` | read the message; the last trace events and the running thread are printed |
| `*** UNEXPECTED TRAP` | `mepc` is the faulting instruction: `make dump IMG=<image>` and search for it |
| `RESULT=TIMEOUT` | a deadlock or a missing wakeup; run `make run IMG=<image>` and read where the output stopped |
| need the exact sequence of events | `make vcd IMG=<image>` for a waveform, or the shell's `trace` command |

## Known limits

* The simulated CPU is slow (about 3.5 cycles per instruction on this multi-cycle core), so the tick is
  100 Hz and timing assertions use a window of one or two ticks.
* There is no formal verification and no randomised scheduling stress beyond the seeded initial state.
* The tests assume a single hart.
