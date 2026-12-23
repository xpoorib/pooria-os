/* POORIA OS kernel linker script (i386, Multiboot ELF loaded at 1 MiB).
 * Identity-mapped at boot: virtual addresses equal physical ones. */
ENTRY(_start)

SECTIONS {
  . = 0x00100000;

  .multiboot : {
    KEEP(*(.multiboot))
  }

  .text.boot : {
    KEEP(*(.text.boot))
  }

  .text : {
    *(.text .text.*)
    *(.rodata .rodata.*)
  }

  .data : {
    *(.data .data.*)
    *(.sdata .sdata.*)
  }

  .bss : {
    _bss_start = .;
    *(.bss .bss.*)
    *(COMMON)
    _bss_end = .;
  }

  __kernel_start = 0x00100000;
  __kernel_end = .;

  /DISCARD/ : {
    *(.comment)
    *(.note*)
    *(.eh_frame*)
  }
}
