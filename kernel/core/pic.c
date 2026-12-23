/* 8259A PIC: remap master to vectors 32..39, slave to 40..47. */
#include "pic.h"
#include "io.h"

#define PIC1_CMD 0x20
#define PIC1_DATA 0x21
#define PIC2_CMD 0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x10
#define ICW1_ICW4 0x01
#define ICW4_8086 0x01

void pic_init(void) {
  uint8_t mask1 = inb(PIC1_DATA);
  uint8_t mask2 = inb(PIC2_DATA);
  outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4);
  io_wait();
  outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4);
  io_wait();
  outb(PIC1_DATA, 0x20); /* master base vector (IRQ0 -> int 32) */
  io_wait();
  outb(PIC2_DATA, 0x28); /* slave base vector (IRQ8 -> int 40) */
  io_wait();
  outb(PIC1_DATA, 0x04); /* slave on IRQ2 */
  io_wait();
  outb(PIC2_DATA, 0x02); /* slave cascade identity */
  io_wait();
  outb(PIC1_DATA, ICW4_8086);
  io_wait();
  outb(PIC2_DATA, ICW4_8086);
  io_wait();
  outb(PIC1_DATA, mask1);
  outb(PIC2_DATA, mask2);
  /* Only timer (0), keyboard (1), cascade (2) and COM1 (4) pass. */
  outb(PIC1_DATA, 0xF8); /* 11111000: IRQ0,1,2 unmasked */
  outb(PIC2_DATA, 0xFF); /* slave fully masked */
}

void pic_send_eoi(int irq) {
  if (irq >= 8) outb(PIC2_CMD, 0x20);
  outb(PIC1_CMD, 0x20);
}

void pic_set_mask(int irq, int masked) {
  uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
  int bit = 1 << (irq & 7);
  uint8_t v = inb(port);
  v = masked ? (uint8_t)(v | bit) : (uint8_t)(v & ~bit);
  outb(port, (uint8_t)v);
}
