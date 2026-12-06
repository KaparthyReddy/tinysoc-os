/* lib/printf.c : kvsnprintf / ksnprintf and a small number parser */
#include <tsos/klib.h>

struct out { char *buf; size_t size; size_t pos; };

static void out_char(struct out *o, char c)
{
    if (o->pos + 1 < o->size) o->buf[o->pos] = c;
    o->pos++;
}

static void out_pad(struct out *o, char c, int n)
{
    while (n-- > 0) out_char(o, c);
}

static void out_num(struct out *o, uint32_t v, unsigned base, bool upper, bool neg, bool prefix,
                    int width, bool left, bool zero, int prec)
{
    static const char lo[] = "0123456789abcdef";
    static const char up[] = "0123456789ABCDEF";
    const char *digits = upper ? up : lo;
    char tmp[12];
    int n = 0;

    if (v == 0) tmp[n++] = '0';
    while (v) {
        if (base == 16) { tmp[n++] = digits[v & 15u]; v >>= 4; }
        else            { tmp[n++] = digits[v % 10u]; v /= 10u; }
    }
    if (prec > 11) prec = 11;
    while (n < prec) tmp[n++] = '0';

    int total = n + (neg ? 1 : 0) + (prefix ? 2 : 0);
    int pad   = (width > total) ? (width - total) : 0;

    if (!left && !zero) out_pad(o, ' ', pad);
    if (neg) out_char(o, '-');
    if (prefix) { out_char(o, '0'); out_char(o, 'x'); }
    if (!left && zero) out_pad(o, '0', pad);
    while (n > 0) out_char(o, tmp[--n]);
    if (left) out_pad(o, ' ', pad);
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };

    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_char(&o, *fmt); continue; }
        fmt++;

        bool left = false, zero = false;
        for (;; fmt++) {
            if (*fmt == '-') left = true;
            else if (*fmt == '0') zero = true;
            else break;
        }

        int width = 0;
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = true; width = -width; }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        }

        int prec = -1;
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
        }

        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z') fmt++;
        if (!*fmt) break;

        switch (*fmt) {
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left) out_pad(&o, ' ', width - 1);
            out_char(&o, c);
            if (left) out_pad(&o, ' ', width - 1);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int len = (int)strnlen(s, prec < 0 ? (size_t)0x7FFFFFFF : (size_t)prec);
            if (!left) out_pad(&o, ' ', width - len);
            for (int i = 0; i < len; i++) out_char(&o, s[i]);
            if (left) out_pad(&o, ' ', width - len);
            break;
        }
        case 'd':
        case 'i': {
            int32_t v = va_arg(ap, int32_t);
            bool neg = v < 0;
            uint32_t u = neg ? (uint32_t)0 - (uint32_t)v : (uint32_t)v;
            out_num(&o, u, 10, false, neg, false, width, left, zero, prec);
            break;
        }
        case 'u':
            out_num(&o, va_arg(ap, uint32_t), 10, false, false, false, width, left, zero, prec);
            break;
        case 'x':
            out_num(&o, va_arg(ap, uint32_t), 16, false, false, false, width, left, zero, prec);
            break;
        case 'X':
            out_num(&o, va_arg(ap, uint32_t), 16, true, false, false, width, left, zero, prec);
            break;
        case 'p':
            out_num(&o, (uint32_t)(uintptr_t)va_arg(ap, void *), 16, false, false, true, 10, false, true, -1);
            break;
        case '%':
            out_char(&o, '%');
            break;
        default:
            out_char(&o, '%');
            out_char(&o, *fmt);
            break;
        }
    }

    if (size) buf[(o.pos < size) ? o.pos : size - 1] = '\0';
    return (int)o.pos;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

bool kparse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    unsigned base = 10;

    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; if (!*s) return false; }

    for (; *s; s++) {
        uint32_t d;
        if (*s >= '0' && *s <= '9')                d = (uint32_t)(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else return false;
        v = (base == 16) ? ((v << 4) | d) : (v * 10u + d);
    }
    *out = v;
    return true;
}
