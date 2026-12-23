/* x86 port I/O and low-level CPU helpers (kernel-internal). */
#ifndef POORIA_IO_H
#define POORIA_IO_H

#include <stdint.h>

static inline void outb(uint16_t port, uint8_t val) {
  __asm__ volatile ("outb %0, %1" :: "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
  uint8_t val;
  __asm__ volatile ("inb %1, %0" : "=a"(val) : "Nd"(port));
  return val;
}
static inline void inw(uint16_t port, uint16_t val) {
  __asm__ volatile ("outw %0, %1" :: "a"(val), "Nd"(port));
}
static inline uint16_t inw16(uint16_t port) {
  uint16_t val;
  __asm__ volatile ("inw %1, %0" : "=a"(val) : "Nd"(port));
  return val;
}
static inline void io_wait(void) { outb(0x80, 0); }

static inline void cli(void) { __asm__ volatile ("cli"); }
static inline void sti(void) { __asm__ volatile ("sti"); }
static inline uint32_t flags_save(void) {
  uint32_t f;
  __asm__ volatile ("pushfl\n\tpopl %0" : "=r"(f));
  return f;
}
static inline void flags_restore(uint32_t f) {
  __asm__ volatile ("pushl %0\n\tpopfl" :: "r"(f));
}
static inline void hlt(void) { __asm__ volatile ("hlt"); }
static inline void halt_forever(void) {
  for (;;) { cli(); hlt(); }
}

#endif
