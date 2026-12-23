/* IDT installation + C dispatch for exceptions and IRQs.
 *
 * GDT/TSS live in boot.S (set up before kmain so the very first entry
 * uses our own segments); this file owns the IDT only. */
#include "idt.h"
#include "pic.h"
#include "pit.h"
#include "keyboard.h"
#include "serial.h"
#include "log.h"
#include "io.h"
#include <string.h>

struct idt_entry {
  uint16_t base_lo;
  uint16_t sel;
  uint8_t zero;
  uint8_t flags;
  uint16_t base_hi;
} __attribute__((packed));

struct idt_ptr {
  uint16_t limit;
  uint32_t base;
} __attribute__((packed));

#define IDT_ENTRIES 256
static struct idt_entry idt[IDT_ENTRIES];
static struct idt_ptr idt_ptr;

extern void isr_0(void);  extern void isr_1(void);  extern void isr_2(void);
extern void isr_3(void);  extern void isr_4(void);  extern void isr_5(void);
extern void isr_6(void);  extern void isr_7(void);  extern void isr_8(void);
extern void isr_9(void);  extern void isr_10(void); extern void isr_11(void);
extern void isr_12(void); extern void isr_13(void); extern void isr_14(void);
extern void isr_15(void); extern void isr_16(void); extern void isr_17(void);
extern void isr_18(void); extern void isr_19(void); extern void isr_20(void);
extern void isr_21(void); extern void isr_22(void); extern void isr_23(void);
extern void isr_24(void); extern void isr_25(void); extern void isr_26(void);
extern void isr_27(void); extern void isr_28(void); extern void isr_29(void);
extern void isr_30(void); extern void isr_31(void);
extern void irq_0(void);  extern void irq_1(void);  extern void irq_2(void);
extern void irq_3(void);  extern void irq_4(void);  extern void irq_5(void);
extern void irq_6(void);  extern void irq_7(void);  extern void irq_8(void);
extern void irq_9(void);  extern void irq_10(void); extern void irq_11(void);
extern void irq_12(void); extern void irq_13(void); extern void irq_14(void);
extern void irq_15(void);
extern void syscall_stub(void);

void pit_tick_isr(void);

static void idt_set(int i, void (*handler)(void), uint8_t flags) {
  uint32_t base = (uint32_t)(uintptr_t)handler;
  idt[i].base_lo = (uint16_t)(base & 0xFFFF);
  idt[i].base_hi = (uint16_t)((base >> 16) & 0xFFFF);
  idt[i].sel = 0x08; /* kernel code selector (boot.S GDT) */
  idt[i].zero = 0;
  idt[i].flags = flags;
}

void load_idt(void) {
  __asm__ volatile ("lidt (%0)" :: "r"(&idt_ptr) : "memory");
}

void idt_init(void) {
  void (*isrs[32])(void) = {
    isr_0, isr_1, isr_2, isr_3, isr_4, isr_5, isr_6, isr_7,
    isr_8, isr_9, isr_10, isr_11, isr_12, isr_13, isr_14, isr_15,
    isr_16, isr_17, isr_18, isr_19, isr_20, isr_21, isr_22, isr_23,
    isr_24, isr_25, isr_26, isr_27, isr_28, isr_29, isr_30, isr_31,
  };
  void (*irqs[16])(void) = {
    irq_0, irq_1, irq_2, irq_3, irq_4, irq_5, irq_6, irq_7,
    irq_8, irq_9, irq_10, irq_11, irq_12, irq_13, irq_14, irq_15,
  };
  memset(idt, 0, sizeof idt);
  for (int i = 0; i < 32; i++) idt_set(i, isrs[i], 0x8E);        /* 32-bit interrupt gate */
  for (int i = 0; i < 16; i++) idt_set(32 + i, irqs[i], 0x8E);
  idt_set(0x80, syscall_stub, 0xEE);                              /* int gate, ring0 callable */
  idt_ptr.limit = (uint16_t)(sizeof idt - 1);
  idt_ptr.base = (uint32_t)(uintptr_t)idt;
  load_idt();
}

static const char *exception_names[32] = {
  "Divide Error", "Debug", "NMI", "Breakpoint", "Overflow",
  "BOUND Range Exceeded", "Invalid Opcode", "Device Not Available",
  "Double Fault", "Coprocessor Segment Overrun", "Invalid TSS",
  "Segment Not Present", "Stack-Segment Fault", "General Protection",
  "Page Fault", "Reserved", "x87 FPU Error", "Alignment Check",
  "Machine Check", "SIMD Floating-Point", "Virtualization",
  "Control Protection", "Reserved", "Reserved", "Reserved",
  "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
  "Reserved", "Reserved",
};

void isr_handler_c(regs_t *r) {
  /* No recovery in v0: an exception means a kernel bug.  Log the full
   * frame (this is also what a future fault-rescue path would need)
   * and panic.  Page faults print CR2/CR3 for diagnosis. */
  if (r->int_no == 14) {
    uint32_t cr2, cr3;
    __asm__ volatile ("movl %%cr2, %0" : "=r"(cr2));
    __asm__ volatile ("movl %%cr3, %0" : "=r"(cr3));
    KLOG_ERROR("PAGE FAULT at 0x%08x err=0x%x cr3=0x%08x", cr2, r->err_code, cr3);
  }
  KLOG_ERROR("EXCEPTION %u (%s) err=0x%x eip=0x%08x cs=0x%x eflags=0x%x",
             r->int_no,
             r->int_no < 32 ? exception_names[r->int_no] : "?",
             r->err_code, r->eip, r->cs, r->eflags);
  KLOG_ERROR("eax=0x%08x ebx=0x%08x ecx=0x%08x edx=0x%08x esi=0x%08x edi=0x%08x ebp=0x%08x esp=0x%08x",
             r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp, r->esp);
  kpanic("unhandled CPU exception %u", r->int_no);
}

void irq_handler_c(regs_t *r) {
  int irq = (int)r->int_no - 32;
  switch (irq) {
    case 0: pit_tick_isr(); break;
    case 1: keyboard_irq(); break;
    case 4: serial_rx_isr(); break;
    case 7:
    case 15:
      /* Spurious IRQ7/15 (the line dropped before acknowledge): the
       * correct response is no EOI at all.  Both are masked in our
       * PIC setup, so this path is purely defensive. */
      return;
    default:
      break;
  }
  pic_send_eoi(irq);
}
