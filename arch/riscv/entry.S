/* arch/riscv/entry.S : boot, trap entry/exit and the context-switch tail.
 *
 * Trap model: every switch happens inside a trap. The trap entry pushes a 144-byte frame on the
 * interrupted thread's stack, moves to the private IRQ stack, calls kernel_trap(frame, cause,
 * tval) and resumes whatever frame it returns. Frame layout = struct trap_frame in arch.h:
 *     0 mepc   4 mstatus   8 x1   12 x2(sp)   16 x3 ...   4*(n+1) xn ...   128 x31
 */
    .equ FRAME_SIZE, 144

    .section .text.init, "ax", @progbits

    .globl _start
_start:
    csrw mie, zero
    csrw mstatus, zero

    li x1,  0
    li x3,  0
    li x4,  0
    li x5,  0
    li x6,  0
    li x7,  0
    li x8,  0
    li x9,  0
    li x10, 0
    li x11, 0
    li x12, 0
    li x13, 0
    li x14, 0
    li x15, 0
    li x16, 0
    li x17, 0
    li x18, 0
    li x19, 0
    li x20, 0
    li x21, 0
    li x22, 0
    li x23, 0
    li x24, 0
    li x25, 0
    li x26, 0
    li x27, 0
    li x28, 0
    li x29, 0
    li x30, 0
    li x31, 0

    la   sp, _irq_stack_top          /* boot runs on the IRQ stack */
    la   t0, _trap_entry
    csrw mtvec, t0

    la   t0, _bss_start
    la   t1, _bss_end
1:  bgeu t0, t1, 2f
    sw   zero, 0(t0)
    addi t0, t0, 4
    j    1b

2:  call kernel_main
3:  wfi
    j    3b

/* ------------------------------------------------------------------ */
    .balign 4
    .globl _trap_entry
_trap_entry:
    addi sp, sp, -FRAME_SIZE
    sw   x1,    8(sp)
    sw   x3,   16(sp)
    sw   x4,   20(sp)
    sw   x5,   24(sp)
    sw   x6,   28(sp)
    sw   x7,   32(sp)
    sw   x8,   36(sp)
    sw   x9,   40(sp)
    sw   x10,  44(sp)
    sw   x11,  48(sp)
    sw   x12,  52(sp)
    sw   x13,  56(sp)
    sw   x14,  60(sp)
    sw   x15,  64(sp)
    sw   x16,  68(sp)
    sw   x17,  72(sp)
    sw   x18,  76(sp)
    sw   x19,  80(sp)
    sw   x20,  84(sp)
    sw   x21,  88(sp)
    sw   x22,  92(sp)
    sw   x23,  96(sp)
    sw   x24, 100(sp)
    sw   x25, 104(sp)
    sw   x26, 108(sp)
    sw   x27, 112(sp)
    sw   x28, 116(sp)
    sw   x29, 120(sp)
    sw   x30, 124(sp)
    sw   x31, 128(sp)

    addi t0, sp, FRAME_SIZE          /* the sp the thread had */
    sw   t0, 12(sp)
    csrr t0, mepc
    sw   t0, 0(sp)
    csrr t0, mstatus
    sw   t0, 4(sp)

    mv   a0, sp                      /* frame */
    csrr a1, mcause
    csrr a2, mtval
    la   sp, _irq_stack_top
    call kernel_trap                 /* returns the frame to resume in a0 */
    mv   sp, a0

_restore:
    lw   t0, 0(sp)
    csrw mepc, t0
    lw   t0, 4(sp)
    csrw mstatus, t0                 /* MPIE selects the interrupt state after mret */
    lw   x1,    8(sp)
    lw   x3,   16(sp)
    lw   x4,   20(sp)
    lw   x5,   24(sp)
    lw   x6,   28(sp)
    lw   x7,   32(sp)
    lw   x8,   36(sp)
    lw   x9,   40(sp)
    lw   x10,  44(sp)
    lw   x11,  48(sp)
    lw   x12,  52(sp)
    lw   x13,  56(sp)
    lw   x14,  60(sp)
    lw   x15,  64(sp)
    lw   x16,  68(sp)
    lw   x17,  72(sp)
    lw   x18,  76(sp)
    lw   x19,  80(sp)
    lw   x20,  84(sp)
    lw   x21,  88(sp)
    lw   x22,  92(sp)
    lw   x23,  96(sp)
    lw   x24, 100(sp)
    lw   x25, 104(sp)
    lw   x26, 108(sp)
    lw   x27, 112(sp)
    lw   x28, 116(sp)
    lw   x29, 120(sp)
    lw   x30, 124(sp)
    lw   x31, 128(sp)
    lw   sp,   12(sp)                /* last: switches to the thread's own stack */
    mret

/* void arch_start_first(struct trap_frame *f): enter the first thread (never returns) */
    .globl arch_start_first
arch_start_first:
    mv   sp, a0
    j    _restore

/* Threads that return from their entry function land here. */
    .globl thread_exit_tramp
thread_exit_tramp:
    li   a0, 0
    call thread_exit
4:  j    4b
