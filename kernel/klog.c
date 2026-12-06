/* kernel/klog.c : console output and leveled logging */
#include <tsos/klog.h>
#include <tsos/klib.h>
#include <tsos/sched.h>
#include <tsos/dev/uart.h>

static int g_level = CONFIG_LOGLEVEL;

void console_write(const char *s, size_t n)
{
    uart_write(s, n);
}

void kprintf(const char *fmt, ...)
{
    char buf[CONFIG_KLOG_LINE];
    va_list ap;

    va_start(ap, fmt);
    int n = kvsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;     /* truncated */
    console_write(buf, (size_t)n);
}

void klog_set_level(int level) { g_level = level; }

void klog(int level, const char *fmt, ...)
{
    static const char *const names[] = { "ERR ", "WARN", "INFO", "DBG " };
    char buf[CONFIG_KLOG_LINE];
    va_list ap;

    if (level > g_level) return;
    if (level < 0) level = 0;
    if (level > LOG_DEBUG) level = LOG_DEBUG;

    int n = ksnprintf(buf, sizeof(buf), "[%u] %s ", tick_now(), names[level]);
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;

    va_start(ap, fmt);
    int m = kvsnprintf(buf + n, sizeof(buf) - (size_t)n, fmt, ap);
    va_end(ap);
    n += m;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    console_write(buf, (size_t)n);
}
