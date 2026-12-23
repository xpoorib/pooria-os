/* Kernel implementation of the klibk platform contract. */
#include "kplatform.h"
#include "console.h"
#include "serial.h"
#include "io.h"
#include "pit.h"
#include "log.h"
#include "task.h"

void kplat_console_write(const char *s, size_t n) {
  console_write(s, n);
}

int kplat_input_getc(void) {
  int c = console_input_getc_nonblock();
  if (c >= 0) return c;
  /* Fallback: poll the UART directly.  Covers bytes that arrived
   * before the RX interrupt was enabled (or a missed IRQ); they go
   * through the same push path so echo/line handling still applies.
   * Races benignly with the IRQ handler: whoever reads the byte
   * from the UART queues it exactly once. */
  c = serial_getc_nonblock();
  if (c >= 0) {
    console_input_push((char)c);
    return console_input_getc_nonblock();
  }
  return -1; /* bare-metal console: no EOF, just nothing yet */
}

void kplat_idle_wait(void) {
  /* An IRQ is expected; if interrupts are off (early boot), just
   * return and let the caller poll again.  IF is checked via pushfl
   * is overkill here: sti is normally on after idt_init. */
  __asm__ volatile ("sti\n\thlt");
}

uint32_t kplat_uptime_ms(void) { return pit_uptime_ms(); }

void kplat_get_date(struct kplat_date *out) { rtc_read(out); }

void kplat_sleep_ms(uint32_t ms) { task_sleep_ms(ms); }

void kplat_exit(int code) { kernel_poweroff(code); }

void kplat_panic(const char *msg) {
  kpanic("%s", msg);
}
