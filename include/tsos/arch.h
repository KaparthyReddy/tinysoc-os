/* include/tsos/arch.h : RISC-V (RV32, machine mode) specifics */
#ifndef TSOS_ARCH_H
#define TSOS_ARCH_H

#include <tsos/types.h>

/* ---- CSRs ---- */
#define csr_read(csr) ({ uint32_t _v; __asm__ volatile ("csrr %0, " #csr : "=r"(_v)); _v; })
#define csr_write(csr, val) \
    __asm__ volatile ("csrw " #csr ", %0" :: "r"((uint32_t)(val)) : "memory")
#define csr_set(csr, val) \
    __asm__ volatile ("csrs " #csr ", %0" :: "r"((uint32_t)(val)) : "memory")
#define csr_clear(csr, val) \
    __asm__ volatile ("csrc " #csr ", %0" :: "r"((uint32_t)(val)) : "memory")

#define MSTATUS_MIE     (1u << 3)
#define MSTATUS_MPIE    (1u << 7)
#define MSTATUS_MPP_M   (3u << 11)

#define MIE_MSIE        (1u << 3)
#define MIE_MTIE        (1u << 7)
#define MIE_MEIE        (1u << 11)

#define MCAUSE_INTERRUPT   0x80000000u
#define CAUSE_ECALL_M      11u
#define IRQ_CODE_SOFT      3u
#define IRQ_CODE_TIMER     7u
#define IRQ_CODE_EXT       11u

/* ---- trap frame: layout is shared with arch/riscv/entry.S (144 bytes) ---- */
struct trap_frame {
    uint32_t mepc;
    uint32_t mstatus;
    uint32_t x[31];          /* x[n - 1] holds register xn (x1 = ra ... x31) */
    uint32_t reserved[3];
};
_Static_assert(sizeof(struct trap_frame) == 144, "trap frame size must match entry.S");
#define TRAP_FRAME_SIZE   144

#define FR(f, n)   ((f)->x[(n) - 1])        /* register xn of a frame */
#define REG_RA     1
#define REG_SP     2
#define REG_A0     10
#define REG_A1     11

/* ---- interrupt masking ---- */
static inline uint32_t arch_irq_save(void)
{
    uint32_t old;
    __asm__ volatile ("csrrci %0, mstatus, 8" : "=r"(old) :: "memory");
    return old & MSTATUS_MIE;
}

static inline void arch_irq_restore(uint32_t flags)
{
    if (flags) __asm__ volatile ("csrsi mstatus, 8" ::: "memory");
}

static inline void arch_irq_disable(void) { __asm__ volatile ("csrci mstatus, 8" ::: "memory"); }
static inline void arch_irq_enable(void)  { __asm__ volatile ("csrsi mstatus, 8" ::: "memory"); }
static inline bool arch_irq_enabled(void) { return (csr_read(mstatus) & MSTATUS_MIE) != 0; }

/* Trap into the kernel and reschedule (ecall with a7 = 0). Returns when this thread runs again. */
static inline void arch_yield(void)
{
    register uint32_t a7 __asm__("a7") = 0;
    __asm__ volatile ("ecall" : : "r"(a7) : "memory");
}

static inline uint32_t arch_cycles(void) { return csr_read(mcycle); }
static inline void arch_wfi(void) { __asm__ volatile ("wfi" ::: "memory"); }

/* ---- implemented in arch/riscv ---- */
struct trap_frame *arch_init_frame(void *stack_top, void (*entry)(void *), void *arg);
void arch_start_first(struct trap_frame *f) __noreturn;
void thread_exit_tramp(void);
void arch_halt(void) __noreturn;

#endif /* TSOS_ARCH_H */
