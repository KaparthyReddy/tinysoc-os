/* include/tsos/klog.h : console output and logging */
#ifndef TSOS_KLOG_H
#define TSOS_KLOG_H

#include <tsos/types.h>
#include <tsos/config.h>

#define LOG_ERR    0
#define LOG_WARN   1
#define LOG_INFO   2
#define LOG_DEBUG  3

void console_write(const char *s, size_t n);
void kprintf(const char *fmt, ...);              /* raw formatted output */
void klog(int level, const char *fmt, ...);      /* "[tick] LEVEL message\n" */
void klog_set_level(int level);

#define pr_err(...)    klog(LOG_ERR,   __VA_ARGS__)
#define pr_warn(...)   klog(LOG_WARN,  __VA_ARGS__)
#define pr_info(...)   klog(LOG_INFO,  __VA_ARGS__)
#define pr_debug(...)  klog(LOG_DEBUG, __VA_ARGS__)

#endif /* TSOS_KLOG_H */
