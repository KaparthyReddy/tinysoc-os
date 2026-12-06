/* drivers/uart.c : interrupt-driven UART.
 *
 *  TX  thread context + irq mode : bytes go into a ring, the TX interrupt drains it one byte per
 *      interrupt (the hardware has no FIFO). A writer blocks on a wait queue when the ring is full.
 *      A console mutex keeps whole messages together (priority inheritance applies to it).
 *      ISR / critical-section / pre-scheduler : polled, after flushing the ring so order is kept.
 *  RX  every received byte is taken in the interrupt into a ring; uart_getc() blocks on a wait queue.
 */
#include <tsos/dev/uart.h>
#include <tsos/sched.h>
#include <tsos/sync.h>
#include <tsos/irq.h>
#include <tsos/soc.h>
#include <tsos/klib.h>
#include <tsos/config.h>

_Static_assert((CONFIG_UART_TX_BUF & (CONFIG_UART_TX_BUF - 1)) == 0, "TX buffer must be a power of two");
_Static_assert((CONFIG_UART_RX_BUF & (CONFIG_UART_RX_BUF - 1)) == 0, "RX buffer must be a power of two");
#define TXM (CONFIG_UART_TX_BUF - 1)
#define RXM (CONFIG_UART_RX_BUF - 1)

static uint8_t  tx_buf[CONFIG_UART_TX_BUF];
static uint8_t  rx_buf[CONFIG_UART_RX_BUF];
static uint32_t tx_head, tx_tail, tx_count;
static uint32_t rx_head, rx_tail, rx_count;
static struct waitq tx_wq, rx_wq;
static struct mutex console_mtx;
static uint32_t ctrl_shadow;
static bool irq_mode, tx_irq_mode, handler_registered;
static struct uart_stats stats;

static void ctrl_update(uint32_t set, uint32_t clr)
{
    uint32_t f = critical_enter();
    ctrl_shadow = (ctrl_shadow | set) & ~clr;
    UART_CTRL = ctrl_shadow;
    critical_exit(f);
}

static void tx_raw(uint8_t c)
{
    while (!(UART_STATUS & UART_ST_TX_READY)) { }
    UART_TXDATA = c;
    stats.tx_bytes++;
}

/* interrupts must be off */
static void drain_ring_sync(void)
{
    while (tx_count) {
        tx_raw(tx_buf[tx_tail]);
        tx_tail = (tx_tail + 1) & TXM;
        tx_count--;
    }
    waitq_wake_all(&tx_wq, TS_OK);
}

void uart_init(void)
{
    waitq_init(&tx_wq);
    waitq_init(&rx_wq);
    mutex_init(&console_mtx);
    tx_head = tx_tail = tx_count = 0;
    rx_head = rx_tail = rx_count = 0;
    irq_mode = tx_irq_mode = false;
    memset(&stats, 0, sizeof(stats));

    ctrl_shadow = 0;
    UART_CTRL = 0;
    UART_STATUS = UART_ST_RX_OVERRUN;
    while (UART_STATUS & UART_ST_RX_VALID) (void)UART_RXDATA;
}

/* ------------------------------------------------------------------ */
/* interrupt handler (TX and RX share one interrupt line)              */
/* ------------------------------------------------------------------ */
static void uart_isr(void *arg)
{
    (void)arg;
    bool got = false;

    if (UART_STATUS & UART_ST_RX_OVERRUN) {
        stats.rx_overrun++;
        UART_STATUS = UART_ST_RX_OVERRUN;
    }
    while (UART_STATUS & UART_ST_RX_VALID) {
        uint8_t b = (uint8_t)(UART_RXDATA & 0xFFu);
        stats.rx_bytes++;
        got = true;
        if (rx_count < CONFIG_UART_RX_BUF) {
            rx_buf[rx_head] = b;
            rx_head = (rx_head + 1) & RXM;
            rx_count++;
        } else {
            stats.rx_dropped++;
        }
    }
    if (got) {
        stats.rx_irqs++;
        waitq_wake_one(&rx_wq, TS_OK);
    }

    if ((ctrl_shadow & UART_CTRL_TX_IRQ_EN) && (UART_STATUS & UART_ST_TX_READY)) {
        stats.tx_irqs++;
        if (tx_count) {
            tx_raw(tx_buf[tx_tail]);
            tx_tail = (tx_tail + 1) & TXM;
            tx_count--;
            waitq_wake_one(&tx_wq, TS_OK);            /* a slot is free */
        }
        if (tx_count == 0) ctrl_update(0, UART_CTRL_TX_IRQ_EN);
    }
}

void uart_enable_irqs(bool tx_irq)
{
    if (!handler_registered) {
        irq_register(IRQ_SRC_UART, uart_isr, NULL);
        handler_registered = true;
    }
    tx_irq_mode = tx_irq;
    irq_mode = true;
    ctrl_update(UART_CTRL_RX_IRQ_EN, 0);
    irq_enable(IRQ_SRC_UART);
}

/* ------------------------------------------------------------------ */
/* transmit                                                            */
/* ------------------------------------------------------------------ */
void uart_putc_sync(char c)
{
    uint32_t f = critical_enter();
    drain_ring_sync();                                /* keep ordering with queued bytes */
    tx_raw((uint8_t)c);
    critical_exit(f);
}

void uart_flush(void)
{
    uint32_t f = critical_enter();
    drain_ring_sync();
    while (!(UART_STATUS & UART_ST_TX_READY)) { }     /* last byte has left the shifter */
    critical_exit(f);
}

static void ring_put(uint8_t c)
{
    uint32_t f = critical_enter();
    while (tx_count == CONFIG_UART_TX_BUF) {
        ctrl_update(UART_CTRL_TX_IRQ_EN, 0);
        waitq_wait(&tx_wq, TICKS_FOREVER);
    }
    tx_buf[tx_head] = c;
    tx_head = (tx_head + 1) & TXM;
    tx_count++;
    ctrl_update(UART_CTRL_TX_IRQ_EN, 0);
    critical_exit(f);
}

void uart_write(const char *s, size_t n)
{
    if (!n) return;

    bool use_ring = irq_mode && tx_irq_mode && sched_running() && !in_isr() && arch_irq_enabled();
    if (!use_ring) {
        uint32_t f = critical_enter();
        drain_ring_sync();
        for (size_t i = 0; i < n; i++) tx_raw((uint8_t)s[i]);
        critical_exit(f);
        return;
    }

    mutex_lock(&console_mtx, TICKS_FOREVER);          /* whole message stays contiguous */
    for (size_t i = 0; i < n; i++) ring_put((uint8_t)s[i]);
    mutex_unlock(&console_mtx);
}

/* ------------------------------------------------------------------ */
/* receive                                                             */
/* ------------------------------------------------------------------ */
int uart_getc(tick_t timeout)
{
    if (!irq_mode) {                                  /* before interrupts are on: poll once */
        if (UART_STATUS & UART_ST_RX_VALID) return (int)(UART_RXDATA & 0xFFu);
        return TS_ETIMEDOUT;
    }

    tick_t start = tick_now();
    uint32_t f = critical_enter();
    int rc = TS_OK;
    int c = 0;

    while (rx_count == 0) {
        if (timeout == NO_WAIT) { rc = TS_ETIMEDOUT; goto out; }
        tick_t rem = timeout;
        if (timeout != TICKS_FOREVER) {
            tick_t used = tick_now() - start;
            if (used >= timeout) { rc = TS_ETIMEDOUT; goto out; }
            rem = timeout - used;
        }
        rc = waitq_wait(&rx_wq, rem);
        if (rc != TS_OK) goto out;
    }
    c = rx_buf[rx_tail];
    rx_tail = (rx_tail + 1) & RXM;
    rx_count--;
out:
    critical_exit(f);
    return (rc == TS_OK) ? c : rc;
}

void uart_set_loopback(bool on)
{
    if (on) ctrl_update(UART_CTRL_LOOPBACK, 0);
    else    ctrl_update(0, UART_CTRL_LOOPBACK);
}

void uart_get_stats(struct uart_stats *s)
{
    uint32_t f = critical_enter();
    *s = stats;
    critical_exit(f);
}

void uart_reset_stats(void)
{
    uint32_t f = critical_enter();
    memset(&stats, 0, sizeof(stats));
    critical_exit(f);
}
