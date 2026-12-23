/* Cooperative round-robin kernel tasks.
 *
 * "main" is a task too: task_system_init() captures the boot stack
 * context as the main task by giving it a TCB whose esp is saved on
 * its first yield (the memo field starts 0 and is only used as
 * storage during a switch through main).  There is no preemption:
 * task_yield() is the only switch point, plus task_exit().
 */
#include "task.h"
#include "pmm.h"
#include "log.h"
#include "pit.h"
#include "io.h"
#include <string.h>

#define MAX_TASKS 16
static task_t tasks_pool[MAX_TASKS];
static task_t *task_list;
static task_t *current;
static int next_id;

extern void context_switch(task_t *old_, task_t *new_);
static void task_trampoline(void);

static void task_trampoline(void) {
  task_t *me = current;
  me->entry(me->arg);
  task_exit();
}

void task_system_init(void) {
  memset(tasks_pool, 0, sizeof tasks_pool);
  task_list = NULL;
  next_id = 1;
  task_t *main_task = &tasks_pool[0];
  main_task->entry = NULL;
  main_task->arg = NULL;
  main_task->state = TASK_RUNNING;
  main_task->id = 0;
  main_task->esp = 0; /* filled by the first context_switch out */
  const char *n = "main";
  for (int i = 0; n[i] && i < 23; i++) main_task->name[i] = n[i];
  main_task->next = task_list;
  task_list = main_task;
  current = main_task;
}

task_t *task_current(void) { return current; }
int task_count(void) {
  int c = 0;
  for (task_t *t = task_list; t; t = t->next) c++;
  return c;
}

task_t *task_create(const char *name, void (*entry)(void *), void *arg,
                    uint32_t stack_bytes) {
  task_t *t = NULL;
  for (int i = 1; i < MAX_TASKS; i++) {
    if (tasks_pool[i].state == 0) { t = &tasks_pool[i]; break; }
  }
  if (!t) return NULL;
  memset(t, 0, sizeof *t);
  uint32_t frames = (stack_bytes + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
  uint32_t phys = pmm_alloc_frames(frames);
  if (!phys) return NULL;
  t->stack_phys = phys;
  t->stack_base = phys;
  t->stack_frames = frames;
  /* fake switch frame at the top of the stack:
   *   esp+0 ebp=0, +4 edi=0, +8 esi=0, +12 ebx=0, +16 ret=trampoline */
  uint32_t *sp = (uint32_t *)(phys + frames * PMM_PAGE_SIZE) - 5;
  sp[0] = 0; sp[1] = 0; sp[2] = 0; sp[3] = 0;
  sp[4] = (uint32_t)(uintptr_t)task_trampoline;
  t->esp = (uint32_t)(uintptr_t)sp;
  t->entry = entry;
  t->arg = arg;
  t->state = TASK_READY;
  t->id = next_id++;
  for (int i = 0; name && name[i] && i < 23; i++) t->name[i] = name[i];
  t->next = task_list;
  task_list = t;
  return t;
}

static task_t *pick_next_after(task_t *from) {
  if (!task_list || !task_list->next && task_list == from) return from;
  task_t *t = from ? from->next : task_list;
  if (!t) t = task_list;
  task_t *start = t;
  for (;;) {
    if ((t->state == TASK_READY || t->state == TASK_RUNNING) && t != from) return t;
    t = t->next ? t->next : task_list;
    if (t == start) return from;
  }
}

void task_yield(void) {
  /* wake due sleepers */
  uint32_t now = pit_uptime_ms();
  for (task_t *t = task_list; t; t = t->next)
    if (t->state == TASK_SLEEPING && (int32_t)(now - t->wake_tick_ms) >= 0)
      t->state = TASK_READY;
  task_t *old = current;
  task_t *next = pick_next_after(old);
  if (next == old) return;
  if (old->state == TASK_RUNNING) old->state = TASK_READY;
  if (next->state == TASK_READY) next->state = TASK_RUNNING;
  current = next;
  context_switch(old, next);
}

void task_exit(void) {
  task_t *old = current;
  old->state = TASK_DONE;
  task_t *next = pick_next_after(old);
  if (next == old) {
    /* nobody left to run: halt (interrupts may still fire) */
    KLOG_WARN("task '%s' exited with no successor; halting", old->name);
    halt_forever();
  }
  current = next;
  if (next->state == TASK_READY) next->state = TASK_RUNNING;
  context_switch(old, next);
  halt_forever(); /* a DONE task is never scheduled again */
}

void task_sleep_ms(uint32_t ms) {
  if (ms == 0) { task_yield(); return; }
  uint32_t deadline = pit_uptime_ms() + ms;
  task_t *me = current;
  /* If other tasks exist, sleep cooperatively; otherwise just wait
   * for timer IRQs directly.  The main task never "sleeps" as a
   * state (it is the fallback context), it polls with yields. */
  int has_others = 0;
  for (task_t *t = task_list; t; t = t->next)
    if (t != me && (t->state == TASK_READY || t->state == TASK_RUNNING)) has_others = 1;
  if (!has_others || me->id == 0) {
    while ((int32_t)(pit_uptime_ms() - deadline) < 0) {
      __asm__ volatile ("sti\n\thlt");
      if (has_others) { task_yield(); }
    }
    return;
  }
  me->state = TASK_SLEEPING;
  me->wake_tick_ms = deadline;
  while ((int32_t)(pit_uptime_ms() - deadline) < 0) {
    task_yield();
    /* task_yield wakes us to READY when due; loop re-checks time */
    if (me->state == TASK_SLEEPING) me->state = TASK_READY;
    __asm__ volatile ("sti\n\thlt");
  }
  me->state = TASK_RUNNING;
}
