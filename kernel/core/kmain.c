/* POORIA OS entry point and boot sequence.
 *
 * Order matters: serial/VGA first (everything logs), then physical
 * memory, paging (identity), heap, CPU descriptors, interrupts, and
 * only then tasks/files/the VM.  The embedded POORIA program (a .pbc
 * compiled on the host with the stock `por` compiler) is loaded,
 * verified by the vendored loader, and executed by the vendored VM
 * inside a cooperative kernel task.  */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "multiboot.h"
#include "console.h"
#include "serial.h"
#include "pmm.h"
#include "vmm.h"
#include "heap.h"
#include "idt.h"
#include "pic.h"
#include "pit.h"
#include "keyboard.h"
#include "task.h"
#include "syscall.h"
#include "ramfs.h"
#include "log.h"
#include "io.h"
#include "vm.h"
#include "embedded_program.h"
#include "kplatform.h"

extern unsigned char stack_bottom[];
extern unsigned char stack_top[];
extern unsigned char gdt_start[];

/* ---- TSS (descriptor lives in boot.S GDT slot 3, selector 0x18) -------- */

struct tss {
  uint32_t prev, esp0, ss0, esp1, ss1, esp2, ss2, cr3;
  uint32_t eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
  uint32_t es, cs, ss, ds, fs, gs, ldt, iomap;
} __attribute__((packed));

static struct tss kernel_tss;

static void cpu_init_tss(void) {
  memset(&kernel_tss, 0, sizeof kernel_tss);
  kernel_tss.esp0 = (uint32_t)(uintptr_t)stack_top;
  kernel_tss.ss0 = 0x10;
  kernel_tss.iomap = sizeof kernel_tss;
  uint32_t base = (uint32_t)(uintptr_t)&kernel_tss;
  unsigned char *desc = gdt_start + 3 * 8;
  desc[2] = (unsigned char)(base & 0xFF);
  desc[3] = (unsigned char)((base >> 8) & 0xFF);
  desc[4] = (unsigned char)((base >> 16) & 0xFF);
  desc[7] = (unsigned char)((base >> 24) & 0xFF);
  __asm__ volatile ("movl $0x18, %%eax\n\tltr %%ax" ::: "eax");
}

/* ---- scheduler self-test -------------------------------------------------- */

struct slice_arg {
  char id;
  int rounds;
  int *count;
};
static char slice_seq[128];
static int slice_seq_len;
static int count_a, count_b;

static void slice_entry(void *p) {
  struct slice_arg *a = (struct slice_arg *)p;
  for (int i = 0; i < a->rounds; i++) {
    if (slice_seq_len < (int)sizeof slice_seq - 1) {
      slice_seq[slice_seq_len++] = a->id;
      slice_seq[slice_seq_len] = 0;
    }
    (*a->count)++;
    task_yield();
  }
}

static struct slice_arg arg_a = {'A', 6, &count_a};
static struct slice_arg arg_b = {'B', 6, &count_b};

static void scheduler_selftest(void) {
  task_t *ta = task_create("slice-a", slice_entry, &arg_a, 64 * 1024);
  task_t *tb = task_create("slice-b", slice_entry, &arg_b, 64 * 1024);
  if (!ta || !tb) kpanic("scheduler self-test: task_create failed");
  while (ta->state != TASK_DONE || tb->state != TASK_DONE) task_yield();
  int alternating = 1;
  for (int i = 1; i < slice_seq_len; i++)
    if (slice_seq[i] == slice_seq[i - 1]) alternating = 0;
  if (count_a != 6 || count_b != 6 || !alternating)
    kpanic("scheduler self-test: bad sequence '%s' (A=%d B=%d)", slice_seq, count_a, count_b);
  KLOG_INFO("scheduler: cooperative self-test PASS (seq=%s)", slice_seq);
}

/* ---- VM run inside a task --------------------------------------------------- */

static int vm_result; /* 0 ok, otherwise debug-exit code */

static void vm_task_entry(void *arg) {
  (void)arg;
  vm_result = 42;
  char *err = NULL;
  console_write_str("===POORIA-PROGRAM-BEGIN===\n");
  KLOG_INFO("pooria: loading embedded %s (%u bytes)", embedded_program_name,
            (unsigned)embedded_program_len);
  Image *im = pbc_load(embedded_program_pbc, embedded_program_len, &err);
  if (!im) {
    KLOG_ERROR("pooria: bytecode load/verify failed: %s", err ? err : "?");
    free(err);
    console_write_str("===POORIA-PROGRAM-END===\n");
    return;
  }
  err = NULL;
  if (image_verify(im, &err) != 0) {
    KLOG_ERROR("pooria: explicit verify failed: %s", err ? err : "?");
    free(err);
    image_free(im);
    free(im);
    console_write_str("===POORIA-PROGRAM-END===\n");
    return;
  }
  KLOG_INFO("pooria: bytecode verified (%d modules, %d protos, %d consts)",
            im->n_modules, im->n_protos, im->n_consts);
  VM *vm = vm_create(im, &err);
  if (!vm) {
    KLOG_ERROR("pooria: vm_create failed: %s", err ? err : "?");
    free(err);
    image_free(im);
    free(im);
    console_write_str("===POORIA-PROGRAM-END===\n");
    return;
  }
  err = NULL;
  int rc = vm_run_program(vm, &err);
  int exit_code = vm->exit_code;
  int exit_requested = vm->exit_requested;
  if (rc != 0) {
    KLOG_ERROR("pooria: program failed: %s", err ? err : "(no message)");
    vm_result = 42;
  } else if (exit_requested && exit_code != 0) {
    KLOG_INFO("pooria: program requested exit(%d)", exit_code);
    vm_result = exit_code < 0 || exit_code > 200 ? 42 : exit_code;
  } else {
    KLOG_INFO("pooria: program completed");
    vm_result = 0;
  }
  free(err);
  vm_destroy(vm);
  image_free(im);
  free(im);
  console_write_str("===POORIA-PROGRAM-END===\n");
}

static uint32_t stack_high_water_used(void) {
  unsigned char *top = stack_top;
  unsigned char *p = stack_bottom;
  while (p < top && *p == 0xA5) p++;
  return (uint32_t)(top - p);
}

/* ---- entry ------------------------------------------------------------------- */

void kmain(uint32_t magic, struct multiboot_info *mb) {
  /* Paint the boot stack so its high-water mark can be reported.
   * The live frames are at the top; painting downwards from the top
   * would clobber them, so paint the whole region except a safety
   * margin at the very top (current usage is a few hundred bytes). */
  {
    unsigned char *lo = stack_bottom;
    unsigned char *hi = stack_top - 8192;
    if (hi > lo) memset(lo, 0xA5, (size_t)(hi - lo));
  }
  serial_init();
  console_init();
  klibk_stdio_init();
  console_write_str("\nPOORIA OS 0.1.0 -- experimental (boot via Multiboot)\n");
  KLOG_INFO("boot: multiboot magic=0x%08x info=%p", magic, (void *)mb);
  if (magic != 0x2BADB002u)
    KLOG_WARN("boot: unexpected bootloader magic (expected 0x2BADB002)");

  pmm_init(mb);
  KLOG_INFO("pmm: tracked %u MiB, free %u MiB", pmm_total_bytes() >> 20,
            pmm_free_bytes() >> 20);
  vmm_init();

  /* virtual-memory self-test: map fresh pages, touch them, release */
  {
    uint32_t virt = vmm_alloc_pages(2, VMM_PAGE_WRITE);
    if (!virt) kpanic("vmm self-test: alloc failed");
    volatile uint32_t *w = (volatile uint32_t *)(uintptr_t)virt;
    w[0] = 0x504F4F52u;
    w[1024] = 0xDEADBEEFu;
    if (w[0] != 0x504F4F52u || w[1024] != 0xDEADBEEFu)
      kpanic("vmm self-test: pattern mismatch");
    vmm_free_pages(virt, 2);
    KLOG_INFO("vmm: map/unmap self-test PASS");
  }

  /* heap carve: largest contiguous run we can get, at least 4 MiB */
  {
    static const uint32_t sizes[] = {32u << 20, 16u << 20, 8u << 20, 4u << 20};
    uint32_t heap_phys = 0;
    uint32_t heap_size = 0;
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
      heap_phys = pmm_alloc_frames(sizes[i] / PMM_PAGE_SIZE);
      if (heap_phys) { heap_size = sizes[i]; break; }
    }
    if (!heap_phys) kpanic("heap: no contiguous %u MiB region", 4u);
    kheap_init((void *)(uintptr_t)heap_phys, heap_size);
    KLOG_INFO("heap: %u MiB at 0x%08x (free %u KiB)", heap_size >> 20, heap_phys,
              (unsigned)(kheap_free_bytes() >> 10));
  }

  cpu_init_tss();
  idt_init();
  pic_init();
  pit_init();
  keyboard_init();
  sti();
  KLOG_INFO("irq: IDT/PIC/PIT(100Hz)/PS2/serial initialised, interrupts on");

  task_system_init();
  syscall_numbers_selftest();
  scheduler_selftest();

  ramfs_init();
  ramfs_seed_demo_files(embedded_program_source);
  KLOG_INFO("fs: ramfs ready (/README.txt, /hello.pooria seeded)");

  task_t *vm_task = task_create("pooria-vm", vm_task_entry, NULL, 512 * 1024);
  if (!vm_task) kpanic("vm: cannot create VM task");
  while (vm_task->state != TASK_DONE) {
    task_yield();
    __asm__ volatile ("sti\n\thlt");
  }

  KLOG_INFO("heap: after VM, free %u KiB (largest block %u KiB)",
            (unsigned)(kheap_free_bytes() >> 10),
            (unsigned)(kheap_largest_free() >> 10));
  KLOG_INFO("stack: boot-stack high-water used %u of 262144 bytes",
            (unsigned)stack_high_water_used());

  if (vm_result == 0) {
    console_write_str("POORIA OS: embedded POORIA program completed successfully\n");
    KLOG_INFO("shutdown: powering off (debug-exit 0)");
    kernel_poweroff(0);
  } else {
    console_write_str("POORIA OS: embedded POORIA program FAILED\n");
    KLOG_ERROR("shutdown: powering off (debug-exit %d)", vm_result);
    kernel_poweroff(vm_result);
  }
}
