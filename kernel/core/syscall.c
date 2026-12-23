/* int 0x80 syscall dispatch (ring 0 self-calls in this milestone --
 * see syscall.h for the honest framing). */
#include "syscall.h"
#include "console.h"
#include "pit.h"
#include "log.h"
#include "io.h"
#include <string.h>

#define SYS_WRITE 0u   /* ebx=fd(1|2) ecx=buf edx=len -> bytes written */
#define SYS_READ 1u    /* ebx=fd(0)   ecx=buf edx=len -> bytes read (nonblocking) */
#define SYS_TICKS 2u   /* -> uptime ms */
#define SYS_PUTC 3u    /* ebx=char */
#define SYS_EXIT 4u    /* ebx=code (never returns) */
#define SYS_LOG 5u     /* ecx=msg */

uint32_t syscall_dispatch(regs_t *r) {
  switch (r->eax) {
    case SYS_PING:
      return SYS_MAGIC;
    case SYS_WRITE: {
      const char *buf = (const char *)(uintptr_t)r->ecx;
      uint32_t len = r->edx;
      if (!buf) return (uint32_t)-14; /* -EFAULT */
      console_write(buf, len);
      return len;
    }
    case SYS_READ: {
      char *buf = (char *)(uintptr_t)r->ecx;
      uint32_t len = r->edx;
      uint32_t n = 0;
      while (n < len) {
        int c = console_input_getc_nonblock();
        if (c < 0) break;
        buf[n++] = (char)c;
      }
      return n;
    }
    case SYS_TICKS:
      return pit_uptime_ms();
    case SYS_PUTC:
      console_putc((char)r->ebx);
      return 0;
    case SYS_EXIT:
      kernel_poweroff((int)r->ebx);
      return 0; /* unreachable */
    case SYS_LOG: {
      const char *msg = (const char *)(uintptr_t)r->ecx;
      klog("SYSCALL", "%s", msg ? msg : "(null)");
      return 0;
    }
    default:
      return (uint32_t)-38; /* -ENOSYS */
  }
}

uint32_t syscall_handler_c(regs_t *r) { return syscall_dispatch(r); }

void syscall_numbers_selftest(void) {
  uint32_t magic = 0, written = 0;
  const char *msg = "syscall: write path ok\n";
  __asm__ volatile (
      "int $0x80"
      : "=a"(magic)
      : "a"(SYS_PING)
      : "memory");
  if (magic != SYS_MAGIC)
    kpanic("syscall self-test: SYS_PING returned 0x%x, want 0x%x", magic, SYS_MAGIC);
  __asm__ volatile (
      "int $0x80"
      : "=a"(written)
      : "a"(SYS_WRITE), "b"(1), "c"(msg), "d"(strlen(msg))
      : "memory");
  if (written != strlen(msg))
    kpanic("syscall self-test: SYS_WRITE returned %u", written);
  KLOG_INFO("syscall: int 0x80 gate ok (ping magic, write %u bytes)", written);
}
