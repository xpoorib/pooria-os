/* Two-level paging: identity map for tracked RAM at boot, then an
 * on-demand high virtual arena (0x40000000..) backed by PMM frames.
 * Page tables themselves come from the PMM and are zeroed on alloc. */
#include "vmm.h"
#include "pmm.h"
#include "log.h"
#include <string.h>

#define PD_ENTRIES 1024
#define PT_ENTRIES 1024
#define ARENA_START 0x40000000u
#define ARENA_END 0x80000000u

typedef uint32_t pde_t;
typedef uint32_t pte_t;

static pde_t *page_directory;
static uint32_t arena_next;

static void invlpg(uint32_t virt) {
  __asm__ volatile ("invlpg (%0)" :: "r"(virt) : "memory");
}

static pte_t *pt_for(uint32_t virt, uint32_t pde_flags, int create) {
  uint32_t pd_idx = virt >> 22;
  pde_t *pde = &page_directory[pd_idx];
  if ((*pde & VMM_PAGE_PRESENT) == 0) {
    if (!create) return NULL;
    uint32_t frame = pmm_alloc_frame();
    if (!frame) return NULL;
    memset((void *)(uintptr_t)frame, 0, PMM_PAGE_SIZE);
    *pde = frame | VMM_PAGE_PRESENT | VMM_PAGE_WRITE | (pde_flags & VMM_PAGE_USER);
  }
  return (pte_t *)(uintptr_t)(*pde & ~0xFFFu);
}

void vmm_init(void) {
  uint32_t pd_frame = pmm_alloc_frame();
  if (!pd_frame) kpanic("vmm: no frame for page directory");
  memset((void *)(uintptr_t)pd_frame, 0, PMM_PAGE_SIZE);
  page_directory = (pde_t *)(uintptr_t)pd_frame;

  uint32_t total = pmm_total_bytes();
  if (total == 0) total = 32u * 1024u * 1024u;
  /* identity-map all tracked physical memory (fill 4 KiB PTEs) */
  for (uint32_t addr = 0; addr < total; addr += PMM_PAGE_SIZE) {
    pte_t *pt = pt_for(addr, 0, 1);
    if (!pt) kpanic("vmm: out of frames building identity map");
    pt[(addr >> 12) & (PT_ENTRIES - 1)] =
        addr | VMM_PAGE_PRESENT | VMM_PAGE_WRITE;
  }
  arena_next = ARENA_START;
  /* enable paging (identity: virtual == physical for current code) */
  __asm__ volatile ("movl %0, %%cr3" :: "r"((uint32_t)(uintptr_t)page_directory) : "memory");
  uint32_t cr0;
  __asm__ volatile ("movl %%cr0, %0" : "=r"(cr0));
  cr0 |= 0x80000001u; /* PG | PE (PE already set, kept explicit) */
  __asm__ volatile ("movl %0, %%cr0" :: "r"(cr0) : "memory");
  KLOG_INFO("vmm: paging on, identity-mapped %u MiB", (unsigned)(total >> 20));
}

int vmm_map_page(uint32_t virt, uint32_t phys, int flags) {
  if ((virt & 0xFFFu) || (phys & 0xFFFu)) return -1;
  pte_t *pt = pt_for(virt, (uint32_t)flags, 1);
  if (!pt) return -2;
  pt[(virt >> 12) & (PT_ENTRIES - 1)] = phys | VMM_PAGE_PRESENT |
      (uint32_t)(flags & (VMM_PAGE_WRITE | VMM_PAGE_USER));
  invlpg(virt);
  return 0;
}

int vmm_unmap_page(uint32_t virt) {
  pte_t *pt = pt_for(virt, 0, 0);
  if (!pt) return -1;
  pt[(virt >> 12) & (PT_ENTRIES - 1)] = 0;
  invlpg(virt);
  return 0;
}

uint32_t vmm_alloc_pages(uint32_t n, int flags) {
  if (n == 0) return 0;
  uint32_t bytes = n * PMM_PAGE_SIZE;
  if (arena_next + bytes > ARENA_END) return 0;
  uint32_t virt = arena_next;
  /* find physical run first so we never half-map on PMM failure */
  uint32_t phys = pmm_alloc_frames(n);
  if (!phys) return 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t v = virt + i * PMM_PAGE_SIZE;
    uint32_t p = phys + i * PMM_PAGE_SIZE;
    if (vmm_map_page(v, p, flags) != 0) {
      pmm_free_frames(phys, n);
      return 0;
    }
    memset((void *)(uintptr_t)v, 0, PMM_PAGE_SIZE);
  }
  arena_next = virt + bytes;
  return virt;
}

int vmm_free_pages(uint32_t virt, uint32_t n) {
  if ((virt & 0xFFFu) != 0) return -1;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t v = virt + i * PMM_PAGE_SIZE;
    pte_t *pt = pt_for(v, 0, 0);
    if (!pt) continue;
    uint32_t phys = pt[(v >> 12) & (PT_ENTRIES - 1)] & ~0xFFFu;
    pt[(v >> 12) & (PT_ENTRIES - 1)] = 0;
    invlpg(v);
    if (phys) pmm_free_frames(phys, 1);
  }
  return 0;
}

uint32_t vmm_virt_base(void) { return arena_next; }
