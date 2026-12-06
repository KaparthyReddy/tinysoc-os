/* include/tsos/klib.h : freestanding string and formatting helpers */
#ifndef TSOS_KLIB_H
#define TSOS_KLIB_H

#include <tsos/types.h>

void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
size_t strnlen(const char *s, size_t max);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
char  *strchr(const char *s, int c);
size_t strlcpy(char *dst, const char *src, size_t size);

/* Supported: %c %s %d %i %u %x %X %p %%, flags '-' and '0', width, .precision, '*', l/h/z ignored.
 * Always NUL-terminates (when size > 0) and returns the length that WOULD have been written. */
int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int ksnprintf(char *buf, size_t size, const char *fmt, ...);

/* parse an unsigned decimal or 0x-hex number; returns false on garbage */
bool kparse_u32(const char *s, uint32_t *out);

#endif /* TSOS_KLIB_H */
