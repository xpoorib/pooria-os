/* POORIA OS platform contract for the freestanding C library ("klibk").
 *
 * klibk never talks to hardware or to a host OS directly.  Every
 * environment service comes through this tiny vtable-like interface,
 * implemented once by the kernel (boot/ports/PIT/PS-2) and once by the
 * hosted test platform (Linux syscalls) in tests/hosted/.  That is what
 * lets the *same* string/printf/heap/VM code run bare-metal and be
 * unit-tested on a developer machine.
 */
#ifndef KPLATFORM_H
#define KPLATFORM_H

#include <stddef.h>
#include <stdint.h>

/* Write raw bytes to the system console (VGA+serial in the kernel,
 * fd 1 in the hosted test platform).  Never blocks forever in a way
 * that matters for formatting; called from stdio's FILE layer. */
void kplat_console_write(const char *s, size_t n);

/* Non-blocking single-byte console input.
 * Returns a byte (0..255), -1 when no byte is available right now,
 * or -2 on end-of-input (hosted platforms only: the bare-metal
 * console is interactive and has no EOF, see kernel console). */
int kplat_input_getc(void);

/* Wait until an interrupt may have made progress possible
 * (kernel: sti;hlt).  Must return after a timer/interrupt event. */
void kplat_idle_wait(void);

/* Monotonic milliseconds since boot / process start. */
uint32_t kplat_uptime_ms(void);

/* Broken-down UTC date/time for the Time.date_map() native. */
struct kplat_date {
  int year, month, day, hour, minute, second, weekday; /* weekday 0=Sunday */
};
void kplat_get_date(struct kplat_date *out);

/* Sleep for roughly ms milliseconds (kernel: timer ticks;
 * hosted test platform: nanosleep syscall). */
void kplat_sleep_ms(uint32_t ms);

/* Terminate the whole system/process with a status code.
 * Kernel: logs, writes the isa-debug-exit port, tries ACPI poweroff,
 * then halts forever.  Never returns. */
void kplat_exit(int code) __attribute__((noreturn));

/* Unrecoverable internal fault (heap corruption, OOM in por_alloc
 * goes through exit(70) instead).  Never returns. */
void kplat_panic(const char *msg) __attribute__((noreturn));

#endif
