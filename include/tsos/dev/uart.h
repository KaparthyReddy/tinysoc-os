/* include/tsos/dev/uart.h : interrupt-driven UART driver */
#ifndef TSOS_DEV_UART_H
#define TSOS_DEV_UART_H

#include <tsos/types.h>

struct uart_stats {
    uint32_t tx_bytes, rx_bytes;
    uint32_t tx_irqs, rx_irqs;
    uint32_t rx_overrun, rx_dropped;
};

void uart_init(void);                         /* polled mode, usable immediately */
void uart_enable_irqs(bool tx_irq);           /* RX interrupts always; TX interrupts optionally */
void uart_putc_sync(char c);                  /* polled, any context */
void uart_flush(void);                        /* wait until every queued byte has left the shifter */
void uart_write(const char *s, size_t n);     /* ring buffer + TX interrupt, or polled in ISR/critical context */
int  uart_getc(tick_t timeout);               /* byte (0..255) or TS_ETIMEDOUT */
void uart_set_loopback(bool on);
void uart_get_stats(struct uart_stats *s);
void uart_reset_stats(void);

#endif /* TSOS_DEV_UART_H */
