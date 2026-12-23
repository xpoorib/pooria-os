/* Cooperative context switch.
 *
 * context_switch(old, new):
 *   push callee-saved regs, save esp into old->esp, load new->esp,
 *   pop regs, ret.  A newly created task's stack is preloaded with a
 *   zeroed register frame whose return address is task_trampoline
 *   (task.c), so the first switch into it "returns" into the
 *   trampoline with current_task already pointing at the task.
 */
    .text
    .globl context_switch
context_switch:
    pushl %ebp
    pushl %edi
    pushl %esi
    pushl %ebx
    movl 20(%esp), %eax    /* old task* (esp+16=ret after 4 pushes) */
    movl %esp, (%eax)
    movl 24(%esp), %eax    /* new task* */
    movl (%eax), %esp
    popl %ebx
    popl %esi
    popl %edi
    popl %ebp
    ret
