/* arch/riscv/arch.c */
#include <tsos/arch.h>
#include <tsos/klib.h>
#include <tsos/soc.h>

/* Build the frame a new thread "returns from": the first restore starts it at `entry(arg)`
 * with interrupts enabled; if it returns it lands in thread_exit_tramp. The frame sits at the
 * top of the stack and is dead as soon as it has been restored. */
struct trap_frame *arch_init_frame(void *stack_top, void (*entry)(void *), void *arg)
{
    struct trap_frame *f = (struct trap_frame *)((uintptr_t)stack_top - sizeof(*f));

    memset(f, 0, sizeof(*f));
    f->mepc    = (uint32_t)(uintptr_t)entry;
    f->mstatus = MSTATUS_MPIE | MSTATUS_MPP_M;
    FR(f, REG_RA) = (uint32_t)(uintptr_t)thread_exit_tramp;
    FR(f, REG_SP) = (uint32_t)(uintptr_t)stack_top;
    FR(f, REG_A0) = (uint32_t)(uintptr_t)arg;
    return f;
}

void arch_halt(void)
{
    arch_irq_disable();
    for (;;) arch_wfi();
}
