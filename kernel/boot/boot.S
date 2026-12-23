/* Multiboot entry: own GDT, clear BSS, switch to the kernel stack,
 * call kmain(multiboot_magic, multiboot_info).
 *
 * QEMU's -kernel loader and GRUB both enter here with EAX=0x2BADB002
 * and EBX pointing at the multiboot info.  We trust nothing about the
 * bootloader's GDT/segments beyond protected mode being on, because
 * the Multiboot spec only guarantees a minimal environment.
 */
    .section .multiboot, "a"
    .align 4
    .globl multiboot_header
multiboot_header:
    .long 0x1BADB002
    .long 0x00010003          /* PF_ADDR | PAGE_ALIGN | MEMORY_INFO */
    .long -(0x1BADB002 + 0x00010003)
    .long multiboot_header    /* header_addr: where the header sits */
    .long __kernel_start      /* load_addr: image base (0x00100000) */
    .long _bss_start          /* load_end_addr: last loaded byte */
    .long _bss_end            /* bss_end_addr */
    .long _start              /* entry_addr */

    .section .text.boot
    .globl _start
_start:
    cli
    cld
    /* Preserve bootloader registers across GDT setup. */
    movl %eax, mb_magic_save
    movl %ebx, mb_info_save
    /* Load our flat GDT and reload segments + CS. */
    lgdt gdt_descriptor
    movl $0x10, %eax
    movl %eax, %ds
    movl %eax, %es
    movl %eax, %fs
    movl %eax, %gs
    movl %eax, %ss
    ljmp $0x08, $gdt_reloaded
gdt_reloaded:
    movl $stack_top, %esp
    /* Clear BSS. */
    movl $_bss_start, %edi
    movl $_bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    rep stosb
    /* Call kmain(magic, info) with the usual cdecl order. */
    pushl mb_info_save
    pushl mb_magic_save
    call kmain
    /* kmain never returns; if it somehow does, hang safely. */
hang:
    cli
    hlt
    jmp hang

    .section .data
    .align 8
    .globl gdt_start
gdt_start:
    .quad 0                              /* null descriptor */
    .word 0xffff                         /* kernel code: base 0, limit 4G */
    .word 0x0000
    .byte 0
    .byte 0x9A                           /* present, ring0, code, exec/read */
    .byte 0xCF                           /* granularity + 32-bit + limit hi */
    .byte 0
    .word 0xffff                         /* kernel data */
    .word 0x0000
    .byte 0
    .byte 0x92                           /* present, ring0, data, read/write */
    .byte 0xCF
    .byte 0
    /* TSS descriptor (base patched by cpu_init at boot, then ltr;
     * present for the future ring3 ABI; v0 never enters ring3). */
    .word 103
    .word 0
    .byte 0
    .byte 0x89                           /* available 32-bit TSS */
    .byte 0x00
    .byte 0
gdt_end:

    .align 4
gdt_descriptor:
    .word gdt_end - gdt_start - 1
    .long gdt_start

    .globl mb_magic_save
mb_magic_save:
    .long 0
    .globl mb_info_save
mb_info_save:
    .long 0
    /* The kernel stack lives in BSS; the linker script reserves it so
     * ELF files stay small.  Symbols come from linker.ld. */

    .section .bss
    .align 16
    .globl stack_bottom
    .globl stack_top
stack_bottom:
    .skip 262144
stack_top:
