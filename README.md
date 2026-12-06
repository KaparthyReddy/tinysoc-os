# tinysoc-os

![CI](https://github.com/kaparthyreddy/tinysoc-os/actions/workflows/ci.yml/badge.svg)

A preemptive kernel and driver framework for the [tinysoc](https://github.com/kaparthyreddy/tinysoc-bringup)
RISC-V SoC: priority scheduler, mutexes with **transitive priority inheritance**, interrupt-driven
drivers, a Linux-style **DMA API over an Sv32 IOMMU**, kernel tracing, and in-kernel tests that run on the **real RTL**.

Everything runs in 64 KiB of SRAM on a machine-mode-only RV32I core with no MMU, no M extension
and a multi-cycle bus. The constraints shaped the design, and the SoC underneath is the author's
own, so every claim in this repository can be checked by running it.

## What is verified, and how

| Layer | What | Status |
|-------|------|--------|
| Kernel tests | 64 test cases in 7 images: scheduler, synchronisation, memory, interrupts and timers, UART, DMA/IOMMU, library | all pass |
| Leak checks | after **every** test: heap bytes, thread count, IOVA pages, page-pool pages, heap integrity, interrupt state, main-thread priority | enforced by the test runner |
| Demos | priority inversion with and without inheritance; DMA + IOMMU permissions, unmapped access, guard pages, shared channel | self-checking, pass |
| Shell sessions | 5 scripted sessions that type into the UART shell and wait for the output (expect/send) | all pass |
| Boot paths | every image runs both preloaded into SRAM and loaded over the UART by the boot ROM (CRC-checked) | CI runs both |
| Random initialisation | every simulation uses random register/memory initial state with its own seed | enabled |

Each run is a cycle-accurate Verilator simulation of the full SoC (CPU, bus, DMA, IOMMU, UART,
interrupt controller), not an emulator, so a scheduler bug shows up as a failing test on the actual
hardware design.

## Quick start

This repository takes its RTL and boot ROM from `tinysoc-bringup`, which must sit **next to** it
(or pass `SOC_DIR=...`):

```
projects/
├── tinysoc-bringup/
└── tinysoc-os/
```

Prerequisites: Verilator 5.x, a RISC-V GCC with `rv32i_zicsr` support, Python 3, make.

```bash
# macOS
brew install verilator riscv64-elf-gcc
# Ubuntu: sudo apt install verilator gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf
#         then add CROSS=riscv64-unknown-elf- to every make command

make check                      # compile everything
make images size                # shell, demos and test images (ELF/BIN/HEX) + sizes
make rom sim                    # boot ROM (from tinysoc-bringup) and the SoC simulator
make run IMG=demo_prio_inversion
make run IMG=t_sync
make run IMG=shell EXP=scripts/sessions/shell_dma.exp      # scripted shell session
make regress ARGS="--seeds 2 --uart"                       # everything
make help
```

The priority-inversion demo prints one line per scenario:

```
prio-inversion demo: hold 8 ticks, medium thread computes 20 ticks
  binary semaphore as lock : high waited 27 ticks
  mutex with inheritance   : high waited 6 ticks
demo PASSED: inheritance removed the inversion
```

## Features

**Kernel**
* 8 priority levels, FIFO ready queues, round-robin time slices, preempted threads return to the head of their queue
* Thread create / exit / join / detach, stack canaries checked on every switch, stack high-water mark
* One blocking primitive (`waitq`: priority-ordered, optional timeout) under mutex, semaphore, message
  queue, event flags, completion and join
* Mutex with owner tracking and **transitive priority inheritance** (chains), direct hand-off on unlock,
  inheritance withdrawn on unlock, timeout and thread exit
* Software timers, a deferred-work queue (bottom halves) served by a kernel worker thread
* First-fit heap with coalescing and an integrity checker, 4 KiB page pool, fixed-size object pools
* Interrupt framework on the INTC claim/complete protocol, spurious-interrupt containment
* Event trace ring buffer (context switches, interrupts, blocks, wakeups), panic with trace tail

**Drivers**
* UART: interrupt-driven RX ring and TX ring with back-pressure, whole-message atomicity through a
  priority-inheriting console mutex, polled fallback for interrupt context and panic
* CLINT tick source with drift-free periodic compare; DMA and IOMMU drivers
* `dma_map` / `dma_unmap` / `dma_memcpy` like the Linux DMA API: IOVA allocator, per-direction
  permissions, a **guard page** after every mapping, TLB flush on unmap, IOMMU faults reported as errors

**Tooling**
* UART shell: `ps`, `mem`, `irq`, `trace`, `dma`, `iommu`, `uart`, `spawn`, `sleep`, `panic`, ...
* In-kernel test framework with leak detection; Verilator harness with a UART decoder and expect/send scripting

## How it is put together

```mermaid
flowchart TB
  subgraph threads
    T1[idle] ~~~ T2[main / app] ~~~ T3[kworker] ~~~ T4[user threads]
  end
  threads -- "ecall: block / sleep / yield / exit" --> TRAP
  subgraph kernel
    TRAP[trap entry: save 144-byte frame<br/>switch to IRQ stack] --> KT[kernel_trap]
    KT --> TICK[tick: sleepers, timers, time slice]
    KT --> IRQ[irq_dispatch: INTC claim/complete]
    KT --> SCH[schedule: highest ready priority]
    SCH --> RET[restore frame, mret]
  end
  IRQ --> DRV[UART / DMA / IOMMU drivers]
  DRV -. work_schedule .-> T3
```

* Every context switch happens inside a trap on a private IRQ stack, which keeps thread stacks small.
* Blocking is always: enter a critical section, queue on a wait queue, `ecall`.
* Interrupt handlers do the minimum and defer the rest to the worker thread.

Details: [`docs/architecture.md`](docs/architecture.md), [`docs/kernel-api.md`](docs/kernel-api.md),
[`docs/driver-model.md`](docs/driver-model.md), [`docs/testing.md`](docs/testing.md).

## Memory budget

The whole system lives in the SoC's 64 KiB SRAM; the linker script refuses an image that does not fit.

| Region | Size |
|--------|------|
| code + read-only data | about 16-22 KiB depending on the image |
| heap (thread stacks, buffers) | 12 KiB |
| other static data (thread table, trace ring, UART rings, ...) | about 5 KiB |
| IRQ stack | 1 KiB |
| IOMMU page-table pool | 12 KiB (page aligned, placed last) |

## Repository layout

```
include/tsos/   public headers (+ dev/ for driver APIs)
arch/riscv/     boot, trap entry/exit, context-switch tail, linker script
lib/            string functions, soft mul/div, printf
kernel/         scheduler, threads, wait queues, sync primitives, timers, workqueue, heap,
                irq framework, trace, log, panic, main
drivers/        uart, clint, iommu, dma
apps/           shell and the two demos
tests/          kernel test framework + 7 test images
tb/             Verilator harness (UART decoder, expect/send scripting)
scripts/        regression runner, bin2hex, shell session scripts
docs/           architecture, kernel API, driver model, testing
```

## Limitations

* Single hart, machine mode only. There is no CPU MMU, so threads are not isolated from each other;
  memory protection is demonstrated on the DMA side only (the IOMMU).
* The UART has no TX FIFO, so interrupt-driven output costs one interrupt per byte.
* No M extension: multiplies and divides are software routines (`lib/divmod.c`).
* One DMA channel, one IOVA window (4 MiB), no scatter-gather.
* A tick of 100 Hz keeps simulation fast; sleep and timeout granularity is 10 ms at that setting.

## License

MIT
