/* COM1 (0x3F8) serial port. */
#ifndef POORIA_SERIAL_H
#define POORIA_SERIAL_H

void serial_init(void);
void serial_putc(char c);
void serial_write(const char *s, unsigned long n);
/* -1 when no byte is waiting, else the byte. */
int serial_getc_nonblock(void);
/* Drain the receiver FIFO into the console input queue (IRQ4). */
void serial_rx_isr(void);

#endif
