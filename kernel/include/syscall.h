/* Kernel syscall gate (int 0x80, ring 0 self-calls in this milestone).
 *
 * ABI v0: eax = number, ebx/ecx/edx/esi/edi = args, eax = result.
 * The gate exists so the future user-task ABI has a stable home; the
 * POORIA VM natives call kernel services directly (same privilege),
 * which is documented rather than disguised as a privilege boundary. */
#ifndef POORIA_SYSCALL_H
#define POORIA_SYSCALL_H

#include <stdint.h>
#include "idt.h"

#define SYS_PING 99u
#define SYS_MAGIC 0x504f4f52u /* "POOR" */

uint32_t syscall_dispatch(regs_t *r);
void syscall_numbers_selftest(void);

#endif
