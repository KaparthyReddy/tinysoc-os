/* kernel/panic.c : panic, exit and error strings */
#include <tsos/kernel.h>
#include <tsos/klog.h>
#include <tsos/klib.h>
#include <tsos/sched.h>
#include <tsos/trace.h>
#include <tsos/soc.h>
#include <tsos/dev/uart.h>
#include "internal.h"

const char *ts_strerror(int err)
{
    switch (err) {
    case TS_OK:        return "ok";
    case TS_ETIMEDOUT: return "timed out";
    case TS_EINVAL:    return "invalid argument";
    case TS_ENOMEM:    return "out of memory";
    case TS_EBUSY:     return "busy";
    case TS_EIO:       return "i/o error";
    case TS_EFAULT:    return "fault";
    case TS_EPERM:     return "not permitted";
    case TS_EDEADLK:   return "deadlock";
    case TS_ENOSPC:    return "no space";
    default:           return "unknown error";
    }
}

void kernel_exit(uint32_t failures)
{
    arch_irq_disable();
    uart_flush();                                   /* polled drain: interrupts are off */
    SYS_TEST_RESULT = failures ? (failures << 1) : 1u;
    arch_halt();
}

void panic(const char *fmt, ...)
{
    static bool panicking;
    char buf[CONFIG_KLOG_LINE];
    va_list ap;

    arch_irq_disable();
    if (panicking) {                                 /* panic while panicking */
        SYS_TEST_RESULT = 0x7Fu << 1;
        arch_halt();
    }
    panicking = true;

    va_start(ap, fmt);
    int n = kvsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;

    kprintf("\n*** KERNEL PANIC: ");
    console_write(buf, (size_t)n);
    kprintf("\n");
    if (g_current)
        kprintf("current thread: %s (id %u), tick %u\n", g_current->name, (uint32_t)g_current->id, tick_now());
    trace_event(TR_PANIC, 0, 0);
    trace_dump(8);

    kernel_exit(0x7F);
}

void panic_exception(const struct trap_frame *f, uint32_t cause, uint32_t tval)
{
    arch_irq_disable();
    kprintf("\n*** UNEXPECTED TRAP: mcause=0x%x mepc=0x%x mtval=0x%x\n", cause, f->mepc, tval);
    kprintf("    ra=0x%x sp=0x%x a0=0x%x\n", FR(f, REG_RA), FR(f, REG_SP), FR(f, REG_A0));
    panic("unexpected trap in %s", g_current ? g_current->name : "boot code");
}
