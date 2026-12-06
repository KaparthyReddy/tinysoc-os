/* drivers/clint.c : machine timer (tick source) and software interrupt */
#include <tsos/timer.h>
#include <tsos/soc.h>
#include <tsos/config.h>

static uint32_t tick_cycles;
static uint64_t next_cmp;

uint64_t clint_mtime(void)
{
    uint32_t hi, lo, hi2;
    do {
        hi  = CLINT_MTIME_HI;
        lo  = CLINT_MTIME_LO;
        hi2 = CLINT_MTIME_HI;
    } while (hi != hi2);
    return ((uint64_t)hi << 32) | lo;
}

/* write HI first with all ones so the compare value never dips below mtime in between */
static void write_cmp(uint64_t v)
{
    CLINT_MTIMECMP_HI = 0xFFFFFFFFu;
    CLINT_MTIMECMP_LO = (uint32_t)v;
    CLINT_MTIMECMP_HI = (uint32_t)(v >> 32);
}

void clint_init(void)
{
    tick_cycles = SYS_CLK_HZ / CONFIG_TICK_HZ;
    if (tick_cycles < 1000u) tick_cycles = 1000u;
    CLINT_MSIP = 0;
    next_cmp = clint_mtime() + tick_cycles;
    write_cmp(next_cmp);
}

void clint_ack_tick(void)
{
    uint64_t now = clint_mtime();
    next_cmp += tick_cycles;
    if (now > next_cmp && (now - next_cmp) > ((uint64_t)tick_cycles << 3))
        next_cmp = now + tick_cycles;                 /* far behind: resynchronise instead of bursting */
    write_cmp(next_cmp);
}

uint32_t clint_tick_cycles(void) { return tick_cycles; }
void clint_raise_soft_irq(void)  { CLINT_MSIP = 1; }
void clint_clear_soft_irq(void)  { CLINT_MSIP = 0; }
