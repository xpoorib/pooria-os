/* Multiboot 1 structures (the bootloader interface kernel/boot/boot.S
 * and the loader in kmain use). */
#ifndef POORIA_MULTIBOOT_H
#define POORIA_MULTIBOOT_H

#include <stdint.h>

#define MULTIBOOT_MAGIC 0x1BADB002u
#define MULTIBOOT_CHECKSUM (-(MULTIBOOT_MAGIC + 0x00000003u))
#define MULTIBOOT_FLAG_PAGE_ALIGN 0x00000001u
#define MULTIBOOT_FLAG_MEMORY_INFO 0x00000002u

struct multiboot_info {
  uint32_t flags;
  uint32_t mem_lower;    /* KiB below 1 MiB */
  uint32_t mem_upper;    /* KiB above 1 MiB */
  uint32_t boot_device;
  uint32_t cmdline;
  uint32_t mods_count;
  uint32_t mods_addr;
  uint32_t syms[4];      /* aout / ELF section header info */
  uint32_t mmap_length;
  uint32_t mmap_addr;
  uint32_t drives_length;
  uint32_t drives_addr;
  uint32_t config_table;
  uint32_t boot_loader_name;
  uint32_t apm_table;
};

struct multiboot_mmap_entry {
  uint32_t size;
  uint64_t addr;
  uint64_t len;
  uint32_t type; /* 1 = usable RAM */
} __attribute__((packed));

/* Kernel image bounds provided by the linker script. */
extern unsigned char __kernel_start[];
extern unsigned char __kernel_end[];

#endif
