/* COM1 serial port: 38400 8n1, FIFO on, RX interrupt enabled.
 * This is the kernel's primary log channel (the QEMU test harness
 * asserts on it) and an alternate console input source. */
#include "serial.h"
#include "io.h"
#include "console.h"

#define COM1 0x3F8
#define COM1_DATA (COM1 + 0)
#define COM1_IER  (COM1 + 1)
#define COM1_IIR  (COM1 + 2)
#define COM1_FCR  (COM1 + 2)
#define COM1_LCR  (COM1 + 3)
#define COM1_MCR  (COM1 + 4)
#define COM1_LSR  (COM1 + 5)
#define COM1_DLL  (COM1 + 0)
#define COM1_DLM  (COM1 + 1)

void serial_init(void) {
  outb(COM1_IER, 0x00);            /* interrupts off while configuring */
  outb(COM1_LCR, 0x80);            /* DLAB */
  outb(COM1_DLL, 0x03);            /* divisor 3 -> 38400 baud */
  outb(COM1_DLM, 0x00);
  outb(COM1_LCR, 0x03);            /* 8 bits, no parity, 1 stop */
  outb(COM1_FCR, 0xC5);            /* FIFO enable, clear TX only (keep RX), 14-byte trig */
  outb(COM1_MCR, 0x0B);            /* DTR + RTS + OUT2 (IRQ gate) */
  outb(COM1_IER, 0x01);            /* enable received-data interrupt */
  /* Preserve any bytes that arrived before the receiver was enabled
   * (e.g. piped test input present since process start): queue them
   * for the console reader instead of discarding them. */
  while (inb(COM1_LSR) & 0x01) console_input_push((char)inb(COM1_DATA));
}

void serial_putc(char c) {
  if (c == '\n') {
    while ((inb(COM1_LSR) & 0x20) == 0) io_wait();
    outb(COM1_DATA, (uint8_t)'\r');
  }
  while ((inb(COM1_LSR) & 0x20) == 0) io_wait();
  outb(COM1_DATA, (uint8_t)c);
}

void serial_write(const char *s, unsigned long n) {
  for (unsigned long i = 0; i < n; i++) serial_putc(s[i]);
}

int serial_getc_nonblock(void) {
  if ((inb(COM1_LSR) & 0x01) == 0) return -1;
  return inb(COM1_DATA);
}

void serial_rx_isr(void) {
  /* Drain the receiver FIFO into the console queue so a burst from
   * the test harness (piped echo input) is fully queued.  Reading IIR
   * acknowledges the interrupt; LSR tells us when the FIFO is empty. */
  (void)inb(COM1_IIR);
  for (;;) {
    int c = serial_getc_nonblock();
    if (c < 0) return;
    console_input_push((char)c);
  }
}
