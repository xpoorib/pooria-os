/* Kernel log and panic.  Log lines go to both consoles with a stable
 * machine-readable shape: "[<ms>][<LEVEL>] message" -- the QEMU test
 * harness greps the serial copy. */
#ifndef POORIA_LOG_H
#define POORIA_LOG_H

void klog(const char *level, const char *fmt, ...);
void kpanic(const char *fmt, ...) __attribute__((noreturn));

#define KLOG_INFO(...)  klog("INFO", __VA_ARGS__)
#define KLOG_WARN(...)  klog("WARN", __VA_ARGS__)
#define KLOG_ERROR(...) klog("ERROR", __VA_ARGS__)
#define KLOG_DEBUG(...) klog("DEBUG", __VA_ARGS__)

/* Power the machine off if possible (ACPI/isa-debug-exit), else halt. */
void kernel_poweroff(int debug_exit_code) __attribute__((noreturn));

#endif
