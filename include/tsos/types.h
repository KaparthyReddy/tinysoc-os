/* include/tsos/types.h : basic types, helpers, error codes */
#ifndef TSOS_TYPES_H
#define TSOS_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

typedef uint32_t tick_t;
#define TICKS_FOREVER   0xFFFFFFFFu
#define NO_WAIT         0u

/* error codes (negative) */
#define TS_OK            0
#define TS_ETIMEDOUT   (-1)
#define TS_EINVAL      (-2)
#define TS_ENOMEM      (-3)
#define TS_EBUSY       (-4)
#define TS_EIO         (-5)
#define TS_EFAULT      (-6)
#define TS_EPERM       (-7)
#define TS_EDEADLK     (-8)
#define TS_ENOSPC      (-9)

const char *ts_strerror(int err);

#define BIT(n)              (1u << (n))
#define ARRAY_SIZE(a)       (sizeof(a) / sizeof((a)[0]))
#define MIN(a, b)           ((a) < (b) ? (a) : (b))
#define MAX(a, b)           ((a) > (b) ? (a) : (b))
#define ALIGN_UP(x, a)      (((x) + ((a) - 1)) & ~((a) - 1))
#define ALIGN_DOWN(x, a)    ((x) & ~((a) - 1))
#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))

#define __noreturn          __attribute__((noreturn))
#define __unused            __attribute__((unused))
#define __weak              __attribute__((weak))

#endif /* TSOS_TYPES_H */
