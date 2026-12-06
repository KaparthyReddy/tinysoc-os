/* include/tsos/kernel.h : kernel entry points, panic and exit */
#ifndef TSOS_KERNEL_H
#define TSOS_KERNEL_H

#include <tsos/types.h>
#include <tsos/arch.h>

void kernel_main(void) __noreturn;

/* Supplied by every image (shell, demo, test runner). Runs as thread "main". */
void app_main(void *arg);

/* End the run: failures == 0 reports PASS to SYSCTRL, anything else FAIL with that code. */
void kernel_exit(uint32_t failures) __noreturn;

void panic(const char *fmt, ...) __noreturn;
struct trap_frame *kernel_trap(struct trap_frame *f, uint32_t cause, uint32_t tval);

#define BUG_ON(cond) \
    do { if (cond) panic("BUG: %s (%s:%d)", #cond, __FILE__, __LINE__); } while (0)

#endif /* TSOS_KERNEL_H */
