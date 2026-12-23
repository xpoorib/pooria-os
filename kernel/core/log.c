/* Kernel logging and panic/poweroff.  Single-threaded cooperative
 * context: formatting into a stack buffer with the klibk printf
 * engine, then one console_write so lines are not interleaved. */
#include "log.h"
#include "console.h"
#include "pit.h"
#include "io.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Port helpers defined below, near the poweroff strategy. */
void outl_debug_exit(int code);
void intw_acpi_poweroff(void);

void klog(const char *level, const char *fmt, ...) {
  char buf[512];
  int n = snprintf(buf, sizeof buf, "[%06u ms][%s] ", pit_uptime_ms(), level);
  if (n < 0) n = 0;
  if (n > (int)sizeof buf - 2) n = (int)sizeof buf - 2;
  va_list ap;
  va_start(ap, fmt);
  int m = vsnprintf(buf + n, sizeof buf - (size_t)n, fmt, ap);
  va_end(ap);
  if (m < 0) m = 0;
  size_t total = (size_t)n + (size_t)m;
  if (total > sizeof buf - 1) total = sizeof buf - 1;
  buf[total++] = '\n';
  buf[total] = 0;
  console_write(buf, total);
}

void kernel_poweroff(int debug_exit_code) __attribute__((noreturn));
void kernel_poweroff(int debug_exit_code) {
  cli();
  /* isa-debug-exit (QEMU test harness): exit status = (code<<1)|1.
   * On real hardware this port write is a no-op. */
  outl_debug_exit(debug_exit_code);
  /* ACPI PM1a/SLP_EN: QEMU/Bochs poweroff port (i440fx: 0xB004).
   * Under QEMU with isa-debug-exit attached the process has already
   * exited at the write above; this is the real-hardware path. */
  intw_acpi_poweroff();
  halt_forever();
}

/* Defined here (not io.h) to keep port constants near the strategy. */
/* QEMU isa-debug-exit (hw/misc/debugexit.c): writing value V makes
 * QEMU exit with host status ((V << 1) | 1) & 0xFF, i.e. write the
 * raw guest code byte: 0 -> rc 1, 42 -> rc 85, 0xEE -> rc 221. */
void outl_debug_exit(int code) { outb(0xF4, (uint8_t)code); }
void intw_acpi_poweroff(void) { inw(0xB004, 0x2000); }

void kpanic(const char *fmt, ...) {
  char buf[512];
  int n = snprintf(buf, sizeof buf, "\n*** KERNEL PANIC ***\n");
  va_list ap;
  va_start(ap, fmt);
  int m = vsnprintf(buf + n, sizeof buf - (size_t)n - 2, fmt, ap);
  va_end(ap);
  if (m < 0) m = 0;
  size_t total = (size_t)n + (size_t)m;
  if (total > sizeof buf - 2) total = sizeof buf - 2;
  buf[total++] = '\n';
  buf[total] = 0;
  console_write(buf, total);
  /* Never returns: debug-exit with 0xEE, ACPI attempt, then halt. */
  kernel_poweroff(0xEE);
}
