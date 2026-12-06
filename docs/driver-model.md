# Driver model

## The pattern

1. `xxx_init()` (called from `kernel_main`) resets the hardware, creates the driver's wait queues,
   mutexes and completions, registers the interrupt handler with `irq_register()` and enables the source.
2. The **interrupt handler** does the minimum: acknowledge the device (a level-sensitive source must
   be quiet when the handler returns), move data between hardware and a driver buffer, and wake
   whoever waits (`complete()`, `sem_post()`, `waitq_wake_one()`) or defer to the worker with
   `work_schedule()`.
3. **Thread-context calls** do the rest: they take the driver mutex if the hardware is shared, start the
   operation, and block on a completion or wait queue with a timeout.
4. Everything shared between the two sides is touched inside `critical_enter()/critical_exit()`.

## UART (`drivers/uart.c`)

* One interrupt line serves both directions. The handler drains every received byte into a 64-byte
  ring and wakes one reader; for TX it moves one byte from the 128-byte ring to the transmitter per
  interrupt (the hardware has no FIFO) and wakes a blocked writer, and it switches the TX interrupt off
  when the ring is empty.
* `uart_write` from a thread takes the **console mutex** so a message stays contiguous, then queues the
  bytes, blocking when the ring is full (back-pressure). From an interrupt handler, a critical section,
  or before the scheduler starts it drains the ring and writes polled, so order is always preserved and
  `panic` can always print.
* `uart_getc(timeout)` blocks on the RX wait queue; overruns and dropped bytes are counted in `uart_get_stats`.

## DMA (`drivers/dma.c`)

* One transfer at a time: `dma_memcpy` takes the DMA mutex (with priority inheritance, so a
  low-priority transfer cannot hold up a high-priority one indefinitely), starts the engine with its
  interrupt enabled and waits on a completion.
* Two interrupt sources feed the same completion: done and error. The handler clears the status bit
  (write-1-to-clear), stores the error code and signals. The engine's error codes map to `TS_EFAULT`
  (IOMMU translation or permission fault), `TS_EIO` (bus error) or `TS_EINVAL` (length/alignment).
* A timeout aborts the transfer (the engine stops at the next word boundary), waits for it to go idle,
  and clears the status, so the channel is usable again.

## IOMMU and the DMA API (`drivers/iommu.c`, `drivers/dma.c`)

The IOMMU translates only the DMA engine's accesses. The driver owns a two-level Sv32 table: one
level-1 page, and one level-0 page serving a 4 MiB window of device addresses starting at `0x4000_0000`.

| Call | Behaviour |
|------|-----------|
| `dma_map(buf, len, dir)` | finds a free run of device pages (plus one **guard page**), maps the buffer's physical pages, returns the device address (page offset preserved); 0 when out of space |
| `dma_unmap(addr, len)` | clears the entries, frees the IOVA run, **flushes the TLB** so a stale translation cannot outlive the mapping |
| `dma_memcpy(dst, src, len, timeout)` | blocking copy between two device addresses |

Permissions follow the direction: `DMA_TO_DEVICE` maps read-only (the device may read the buffer), the
other directions map read/write. A RISC-V PTE cannot express write-only, so "device writes, never
reads" is not available.

Protection you get, all exercised by `t_dma` and `demo_dma_iommu`:

* a write through a read-only mapping faults (`TS_EFAULT`) and the memory is untouched
* an address that was never mapped, or was unmapped, faults
* running off the end of a buffer lands in the guard page and faults instead of touching the next mapping
* a raw physical address is not a valid device address

The IOMMU's own fault interrupt records the fault type and address (`iommu_get_stats`) and clears the
latch so the next fault is captured. The mapping granularity is a page, so a mapped buffer exposes the
whole page it lives in.

## Adding a driver

1. Add `drivers/foo.c` and `include/tsos/dev/foo.h`; the Makefile picks up `drivers/*.c` automatically.
2. Pick the interrupt source in `include/tsos/soc.h` and register a handler in `foo_init()`.
3. Call `foo_init()` from `kernel_main()` (`kernel/main.c`) after `intc_init()`.
4. Write a test image `tests/t_foo.c` with `KTEST`/`KASSERT`; it is built, run and leak-checked
   automatically by `make regress`.
