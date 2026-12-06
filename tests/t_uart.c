/* tests/t_uart.c : interrupt-driven UART (loopback keeps everything inside the SoC) */
#include "ktest.h"
#include <tsos/dev/uart.h>

static void drain_rx(void)
{
    while (uart_getc(NO_WAIT) >= 0) { }
}

KTEST(loopback_roundtrip)
{
    static const char msg[] = "0123456789";
    struct uart_stats st;

    uart_set_loopback(true);
    drain_rx();
    uart_reset_stats();
    uart_write(msg, 10);
    for (int i = 0; i < 10; i++) {
        int c = uart_getc(ms_to_ticks(200));
        KASSERT_EQ(c, (uint8_t)msg[i]);            /* in order, through the RX interrupt and ring */
    }
    KASSERT_EQ(uart_getc(NO_WAIT), TS_ETIMEDOUT);
    uart_get_stats(&st);
    KASSERT_EQ(st.rx_bytes, 10u);
    KASSERT(st.rx_irqs >= 1);
    KASSERT_EQ(st.rx_dropped, 0u);
    uart_set_loopback(false);
    return 0;
}

KTEST(rx_timeout)
{
    uart_set_loopback(true);
    drain_rx();
    tick_t t0 = tick_now();
    KASSERT_EQ(uart_getc(2), TS_ETIMEDOUT);
    KASSERT((tick_now() - t0) >= 2);
    KASSERT_EQ(uart_getc(NO_WAIT), TS_ETIMEDOUT);
    uart_set_loopback(false);
    return 0;
}

static void delayed_tx(void *arg)
{
    (void)arg;
    thread_sleep(3);
    uart_write("Z", 1);
}

KTEST(getc_blocks_until_data)
{
    uart_set_loopback(true);
    drain_rx();
    struct thread *t = thread_create("late-tx", delayed_tx, NULL, PRIO_NORMAL, 0, 0);
    KASSERT(t != NULL);

    tick_t t0 = tick_now();
    int c = uart_getc(ms_to_ticks(500));           /* main blocks; the interrupt wakes it */
    tick_t dt = tick_now() - t0;
    KASSERT_EQ(c, 'Z');
    KASSERT(dt >= 3 && dt <= 8);
    KASSERT_EQ(thread_join(t, NULL, TICKS_FOREVER), TS_OK);
    uart_set_loopback(false);
    return 0;
}

KTEST(tx_ring_backpressure)
{
    char line[200];
    struct uart_stats st;

    for (int i = 0; i < 199; i++) line[i] = '.';
    line[199] = '\n';

    uart_reset_stats();
    uart_write(line, sizeof(line));                /* larger than the 128-byte ring: writer must block */
    KASSERT(WAIT_UNTIL((uart_get_stats(&st), st.tx_bytes == 200), 60));
    KASSERT_EQ(st.tx_bytes, 200u);
#if CONFIG_UART_TX_IRQ
    KASSERT(st.tx_irqs >= 100);                    /* really interrupt driven */
#endif
    return 0;
}

KTEST(rx_ring_overflow_is_counted)
{
    char buf[100];
    struct uart_stats st;

    uart_set_loopback(true);
    drain_rx();
    uart_reset_stats();
    for (int i = 0; i < 100; i++) buf[i] = (char)('A' + (i % 26));
    uart_write(buf, sizeof(buf));
    KASSERT(WAIT_UNTIL((uart_get_stats(&st), st.rx_bytes + st.rx_overrun >= 100), 60));
    thread_sleep(2);
    uart_get_stats(&st);
    KASSERT(st.rx_dropped + st.rx_overrun >= 30);  /* nobody was reading: the 64-byte ring overflowed */

    int n = 0;
    while (uart_getc(NO_WAIT) >= 0) n++;
    KASSERT(n <= CONFIG_UART_RX_BUF && n >= 50);
    uart_set_loopback(false);
    return 0;
}

KTEST(irq_counter_and_clean_state)
{
    KASSERT(irq_count(IRQ_SRC_UART) > 0);          /* the earlier tests used the interrupt */
    KASSERT_EQ(irq_spurious(), 0u);
    KASSERT_EQ(UART_STATUS & UART_ST_RX_OVERRUN, 0u);
    return 0;
}

static const struct ktest_case cases[] = {
    KCASE(loopback_roundtrip), KCASE(rx_timeout), KCASE(getc_blocks_until_data),
    KCASE(tx_ring_backpressure), KCASE(rx_ring_overflow_is_counted), KCASE(irq_counter_and_clean_state),
};
KTEST_MAIN(cases)
