/* System console: VGA text mode + COM1 serial mirror, and the shared
 * console input queue fed by the PS/2 keyboard and serial RX IRQs. */
#ifndef POORIA_CONSOLE_H
#define POORIA_CONSOLE_H

#include <stddef.h>
#include <stdint.h>

void console_init(void);
void console_putc(char c);
void console_write(const char *s, size_t n);
void console_write_str(const char *s);

/* Push a byte into the input queue, echoing printable input to the
 * console (line discipline).  Called from IRQ handlers. */
void console_input_push(char c);
/* Non-blocking dequeue: byte, or -1 when empty. */
int console_input_getc_nonblock(void);

#endif
