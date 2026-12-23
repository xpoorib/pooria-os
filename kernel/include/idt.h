/* IDT, exception and IRQ dispatch.  Assembly stubs in idt.S build the
 * register frame; the C handlers here log and (for exceptions) panic. */
#ifndef POORIA_IDT_H
#define POORIA_IDT_H

#include <stdint.h>

typedef struct {
  uint32_t gs, fs, es, ds;
  uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
  uint32_t int_no, err_code;
  uint32_t eip, cs, eflags, user_esp, ss;
} regs_t;

void idt_init(void);
void load_idt(void);
void isr_handler_c(regs_t *r);
void irq_handler_c(regs_t *r);

/* syscall gate (int 0x80), defined in syscall.c */
uint32_t syscall_handler_c(regs_t *r);

#endif
