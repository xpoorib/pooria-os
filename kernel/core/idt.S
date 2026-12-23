/* IDT stubs.  Exception and IRQ stubs push placeholder error codes so
 * the C handlers always see the same regs_t frame (see idt.h for the
 * field order, which is exactly the stack layout built here).
 *
 * Stack after stubs jump to common handlers:
 *   [ss][useresp][eflags][cs][eip]      (pushed by CPU)
 *   [err_code][int_no]                  (pushed by stub)
 *   ds es fs gs (pushed below, gs last -> lowest address) ... see push
 * order in common and the matching pop order in iret path.
 */
    .text
    .globl isr_common_stub
    .globl irq_common_stub
    .globl syscall_stub
    .extern isr_handler_c
    .extern irq_handler_c
    .extern syscall_handler_c

isr_common_stub:
    pusha
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs
    movl $0x10, %eax
    movl %eax, %ds
    movl %eax, %es
    movl %eax, %fs
    movl %eax, %gs
    pushl %esp            /* arg1: regs_t* = frame base (the gs slot) */
    call isr_handler_c
    addl $4, %esp
    popl %gs
    popl %fs
    popl %es
    popl %ds
    popa
    addl $8, %esp        /* int_no + err_code */
    iret

irq_common_stub:
    pusha
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs
    movl $0x10, %eax
    movl %eax, %ds
    movl %eax, %es
    movl %eax, %fs
    movl %eax, %gs
    pushl %esp            /* arg1: regs_t* = frame base (the gs slot) */
    call irq_handler_c
    addl $4, %esp
    popl %gs
    popl %fs
    popl %es
    popl %ds
    popa
    addl $8, %esp
    iret

/* int 0x80: like irq stub, but the C handler's return value must
 * survive popa.  popa would restore the saved EAX, so before popping
 * we store the handler result over the saved-EAX slot.  Layout after
 * pusha + 4 segment pushes: saved EAX sits at esp+44 (pusha frame:
 * edi,esi,ebp,esp,ebx,edx,ecx,eax -> eax at offset 28, plus 16);
 * with the arg push live it is at esp+48.  Note this stub pushes no
 * int_no/err_code slots, so regs_t's tail fields are shifted by 8
 * relative to the CPU frame; syscall_dispatch only uses eax..edx,
 * whose offsets are unaffected. */
syscall_stub:
    pusha
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs
    movl $0x10, %eax
    movl %eax, %ds
    movl %eax, %es
    movl %eax, %fs
    movl %eax, %gs
    pushl %esp            /* arg1: regs_t* = frame base (the gs slot) */
    call syscall_handler_c
    /* saved-EAX slot is at 44+4=48 while the arg push is live */
    movl %eax, 48(%esp)
    addl $4, %esp
    popl %gs
    popl %fs
    popl %es
    popl %ds
    popa
    /* NOTE: no int_no/err_code slots were pushed here (unlike the
     * common stubs), so esp already points at the CPU frame. */
    iret

/* Per-vector stub macros. */
    .macro ISR_NOERR n
    .globl isr_\n
isr_\n:
    cli
    pushl $0
    pushl $\n
    jmp isr_common_stub
    .endm

    .macro ISR_ERR n
    .globl isr_\n
isr_\n:
    cli
    pushl $\n
    jmp isr_common_stub
    .endm

    .macro IRQ n, vec
    .globl irq_\n
irq_\n:
    cli
    pushl $0
    pushl $\vec
    jmp irq_common_stub
    .endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR 8
ISR_NOERR 9
ISR_ERR 10
ISR_ERR 11
ISR_ERR 12
ISR_ERR 13
ISR_ERR 14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR 17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_NOERR 30
ISR_NOERR 31

IRQ 0, 32
IRQ 1, 33
IRQ 2, 34
IRQ 3, 35
IRQ 4, 36
IRQ 5, 37
IRQ 6, 38
IRQ 7, 39
IRQ 8, 40
IRQ 9, 41
IRQ 10, 42
IRQ 11, 43
IRQ 12, 44
IRQ 13, 45
IRQ 14, 46
IRQ 15, 47
