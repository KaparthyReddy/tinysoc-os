/* include/tsos/trace.h : kernel event trace (ring buffer of timestamped events) */
#ifndef TSOS_TRACE_H
#define TSOS_TRACE_H

#include <tsos/types.h>

enum trace_event {
    TR_SWITCH = 1,   /* a = previous thread id, b = next thread id */
    TR_IRQ,          /* a = interrupt source (0 = timer, 0xFF = software) */
    TR_BLOCK,        /* a = thread id */
    TR_WAKE,         /* a = thread id */
    TR_SLEEP,        /* a = thread id, b = ticks */
    TR_USER,         /* a, b = caller defined (tests and demos) */
    TR_PANIC
};

struct trace_entry {
    uint32_t cycle;
    uint32_t seq;
    uint32_t ev;
    uint32_t a, b;
};

void     trace_event(uint32_t ev, uint32_t a, uint32_t b);    /* interrupt-safe */
uint32_t trace_total(void);                                   /* events recorded since boot/clear */
bool     trace_get(uint32_t back, struct trace_entry *out);   /* back = 0 is the newest */
void     trace_clear(void);
void     trace_dump(uint32_t n);                              /* newest n events, oldest first */
const char *trace_event_name(uint32_t ev);

#endif /* TSOS_TRACE_H */
