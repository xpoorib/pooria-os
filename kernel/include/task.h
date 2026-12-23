/* Cooperative kernel tasks (no preemption, no ring 3 yet).
 *
 * A task is a kernel stack plus an entry function.  task_yield()
 * round-robins to the next ready task with a classic register-switch
 * (context_switch in task.S).  Timer/keyboard IRQs never switch tasks;
 * sleep_ms() and blocking input poll with task_yield()+hlt so other
 * tasks progress.  This is a stepping stone: the roadmap (docs/
 * KERNEL.md) describes how preemptive scheduling and user tasks would
 * layer on the same TCB. */
#ifndef POORIA_TASK_H
#define POORIA_TASK_H

#include <stdint.h>

#define TASK_READY 1
#define TASK_RUNNING 2
#define TASK_DONE 3
#define TASK_SLEEPING 4

typedef struct task task_t;
struct task {
  uint32_t esp;          /* saved stack pointer (context_switch) */
  void (*entry)(void *arg);
  void *arg;
  int state;
  int id;
  uint32_t wake_tick_ms;
  char name[24];
  uint32_t stack_base;
  uint32_t stack_phys;   /* PMM frames backing the stack */
  uint32_t stack_frames;
  struct task *next;
};

void task_system_init(void);           /* creates the "main" task context */
task_t *task_current(void);
task_t *task_create(const char *name, void (*entry)(void *), void *arg,
                    uint32_t stack_bytes);
void task_yield(void);
void task_exit(void) __attribute__((noreturn));
void task_sleep_ms(uint32_t ms);
int task_count(void);

#endif
