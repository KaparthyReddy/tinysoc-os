/* tests/t_trace.c : trace buffer, printf/string/arithmetic library, time conversions */
#include "ktest.h"

static void noop_fn(void *arg) { (void)arg; }

KTEST(trace_records_context_switches)
{
    uint32_t main_id = thread_current()->id;
    trace_clear();

    struct thread *t = thread_create("tr", noop_fn, NULL, PRIO_HIGH, 0, 0);   /* preempts us, exits */
    KASSERT(t != NULL);
    uint32_t tid = t->id;
    KASSERT_EQ(thread_join(t, NULL, TICKS_FOREVER), TS_OK);

    bool to_it = false, back = false, woke = false;
    struct trace_entry e;
    for (uint32_t i = 0; trace_get(i, &e); i++) {
        if (e.ev == TR_SWITCH && e.a == main_id && e.b == tid) to_it = true;
        if (e.ev == TR_SWITCH && e.a == tid && e.b == main_id) back = true;
        if (e.ev == TR_WAKE && e.a == tid) woke = true;
    }
    KASSERT(woke);
    KASSERT(to_it);
    KASSERT(back);
    return 0;
}

KTEST(trace_ring_wraps)
{
    trace_clear();
    for (uint32_t i = 0; i < CONFIG_TRACE_ENTRIES + 10; i++) trace_event(TR_USER, i, ~i);

    struct trace_entry e;
    uint32_t k = 0;
    while (trace_get(k, &e) && e.ev != TR_USER) k++;            /* skip interleaved kernel events */
    KASSERT(e.ev == TR_USER);
    KASSERT_EQ(e.a, CONFIG_TRACE_ENTRIES + 9);                  /* the newest user event */
    KASSERT_EQ(e.b, ~(uint32_t)(CONFIG_TRACE_ENTRIES + 9));

    struct trace_entry n0, n1;
    KASSERT(trace_get(0, &n0) && trace_get(1, &n1));
    KASSERT_EQ(n0.seq, n1.seq + 1);                             /* sequence numbers are consecutive */
    KASSERT(!trace_get(CONFIG_TRACE_ENTRIES, &e));              /* older than the ring */
    KASSERT(trace_total() >= CONFIG_TRACE_ENTRIES + 10);
    return 0;
}

KTEST(printf_formats)
{
    char b[64];

    ksnprintf(b, sizeof(b), "%d|%5d|%-5d|%05d|%u", -42, 42, 42, 42, 4000000000u);
    KASSERT(strcmp(b, "-42|   42|42   |00042|4000000000") == 0);
    ksnprintf(b, sizeof(b), "%x %X %08x %c%c", 0xdeadbeefu, 0xdeadbeefu, 0xabcu, 'o', 'k');
    KASSERT(strcmp(b, "deadbeef DEADBEEF 00000abc ok") == 0);
    ksnprintf(b, sizeof(b), "[%s][%6s][%-6s][%.2s]", "abc", "abc", "abc", "abc");
    KASSERT(strcmp(b, "[abc][   abc][abc   ][ab]") == 0);
    ksnprintf(b, sizeof(b), "%d %05d", (int32_t)0x80000000u, -42);
    KASSERT(strcmp(b, "-2147483648 -0042") == 0);
    ksnprintf(b, sizeof(b), "100%% %*d %s", 6, 42, (const char *)NULL);
    KASSERT(strcmp(b, "100%     42 (null)") == 0);
    ksnprintf(b, sizeof(b), "%p", (void *)0x20001234);
    KASSERT(strcmp(b, "0x20001234") == 0);
    ksnprintf(b, sizeof(b), "%lu %zu %hd", 7ul, (size_t)8, (short)9);        /* length modifiers are accepted */
    KASSERT(strcmp(b, "7 8 9") == 0);
    return 0;
}

KTEST(printf_truncation)
{
    char b[8];
    memset(b, 'X', sizeof(b));
    int n = ksnprintf(b, 5, "%s", "abcdefgh");
    KASSERT_EQ(n, 8);                                           /* the length it WOULD have needed */
    KASSERT(strcmp(b, "abcd") == 0);
    KASSERT_EQ(b[5], 'X');                                      /* nothing written past the limit */
    KASSERT_EQ(ksnprintf(NULL, 0, "%d", 12345), 5);             /* size 0: just measure */
    return 0;
}

KTEST(string_functions)
{
    char b[16];
    KASSERT_EQ(strlen("hello"), 5u);
    KASSERT_EQ(strnlen("hello", 3), 3u);
    KASSERT(strcmp("abc", "abd") < 0 && strcmp("b", "a") > 0 && strcmp("x", "x") == 0);
    KASSERT(strncmp("abcdef", "abcxyz", 3) == 0 && strncmp("abcdef", "abcxyz", 4) != 0);
    KASSERT(strchr("abc", 'c') != NULL && strchr("abc", 'z') == NULL);
    KASSERT(memcmp("abc", "abd", 3) < 0 && memcmp("abc", "abc", 3) == 0);

    KASSERT_EQ(strlcpy(b, "hello world", 6), 11u);              /* returns the source length */
    KASSERT(strcmp(b, "hello") == 0);                           /* truncated and terminated */

    strlcpy(b, "abcdef", sizeof(b));
    memmove(b + 2, b, 4);                                       /* overlapping, forwards */
    KASSERT(strcmp(b, "ababcd") == 0);
    strlcpy(b, "abcdef", sizeof(b));
    memmove(b, b + 2, 4);                                       /* overlapping, backwards */
    KASSERT(memcmp(b, "cdefef", 6) == 0);

    uint32_t v = 0;
    KASSERT(kparse_u32("123", &v) && v == 123);
    KASSERT(kparse_u32("0x1F", &v) && v == 31);
    KASSERT(!kparse_u32("12a", &v) && !kparse_u32("", &v) && !kparse_u32("0x", &v) && !kparse_u32(NULL, &v));
    return 0;
}

KTEST(soft_multiply_divide)
{
    volatile int32_t a = -7, b = 2;
    KASSERT_EQ(a / b, -3);
    KASSERT_EQ(a % b, -1);
    KASSERT_EQ((-a) / b, 3);

    volatile uint32_t ua = 4000000000u, ub = 7;
    KASSERT_EQ(ua / ub, 571428571u);
    KASSERT_EQ(ua % ub, 3u);

    volatile uint32_t m1 = 65535, m2 = 65537;
    KASSERT_EQ(m1 * m2, 0xFFFFFFFFu);
    volatile int32_t n1 = -1234, n2 = 5678;
    KASSERT_EQ(n1 * n2, (uint32_t)-7007852);
    return 0;
}

KTEST(time_conversions)
{
    KASSERT_EQ(ms_to_ticks(0), 0u);
    KASSERT_EQ(ms_to_ticks(1), 1u);                             /* never rounds a non-zero wait down to zero */
    KASSERT_EQ(ms_to_ticks(10), 1u);
    KASSERT_EQ(ms_to_ticks(25), 3u);
    KASSERT_EQ(ticks_to_ms(5), 50u);
    return 0;
}

KTEST(error_strings)
{
    KASSERT(strcmp(ts_strerror(TS_OK), "ok") == 0);
    KASSERT(strcmp(ts_strerror(TS_ETIMEDOUT), "timed out") == 0);
    KASSERT(strcmp(ts_strerror(TS_EFAULT), "fault") == 0);
    KASSERT(strcmp(ts_strerror(-1000), "unknown error") == 0);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(trace_records_context_switches), KCASE(trace_ring_wraps), KCASE(printf_formats),
    KCASE(printf_truncation), KCASE(string_functions), KCASE(soft_multiply_divide),
    KCASE(time_conversions), KCASE(error_strings),
};
KTEST_MAIN(cases)
