/* Physical memory manager over the Multiboot memory map.
 *
 * Bitmap covers PMM_MAX_PHYS (512 MiB).  All frames start "used";
 * usable regions from the multiboot mmap are then freed, the kernel
 * image and low 1 MiB stay reserved, and a minimum contiguous block
 * search backs the heap carve.  When QEMU/GRUB supplies no mmap we
 * fall back to assuming [1 MiB, 32 MiB) is RAM (logged loudly --
 * that fallback exists for early emulator experiments, the normal
 * path always has a map). */
#include "pmm.h"
#include "log.h"
#include <string.h>

#define FRAME_COUNT (PMM_MAX_PHYS / PMM_PAGE_SIZE)
#define BITMAP_WORDS (FRAME_COUNT / 32)

static uint32_t pmm_bits[BITMAP_WORDS];
static uint32_t phys_highest; /* one past the last tracked byte */
static uint32_t free_bytes_cache;

static int frame_used(uint32_t idx) {
  return (pmm_bits[idx >> 5] >> (idx & 31)) & 1u;
}
static void frame_set(uint32_t idx) { pmm_bits[idx >> 5] |= (1u << (idx & 31)); }
static void frame_clear(uint32_t idx) { pmm_bits[idx >> 5] &= ~(1u << (idx & 31)); }

static void mark_range(uint32_t addr, uint32_t len, int used) {
  uint32_t first = addr / PMM_PAGE_SIZE;
  uint32_t last = (addr + len + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
  if (last > FRAME_COUNT) last = FRAME_COUNT;
  for (uint32_t i = first; i < last; i++) {
    if (used) frame_set(i);
    else frame_clear(i);
  }
}

void pmm_init(const struct multiboot_info *mb) {
  memset(pmm_bits, 0xFF, sizeof pmm_bits);
  free_bytes_cache = 0;
  /* reserve low 1 MiB always (BIOS/VGA/multiboot info live there) */
  mark_range(0, 0x100000u, 1);
  /* reserve the kernel image itself */
  uint32_t kstart = (uint32_t)__kernel_start & ~(PMM_PAGE_SIZE - 1);
  uint32_t kend = (uint32_t)__kernel_end;
  mark_range(kstart, kend - kstart, 1);
  phys_highest = 0x400000u; /* fallback end, refined below */

  int have_map = 0;
  if (mb && (mb->flags & 0x40u) && mb->mmap_addr && mb->mmap_length) {
    have_map = 1;
    uint32_t off = 0;
    while (off + sizeof(uint32_t) <= mb->mmap_length) {
      struct multiboot_mmap_entry *e =
          (struct multiboot_mmap_entry *)(uintptr_t)(mb->mmap_addr + off);
      uint32_t size = e->size;
      if (size < 20) break;
      if (e->type == 1) {
        uint64_t top = e->addr + e->len;
        if (top > phys_highest) phys_highest = top > PMM_MAX_PHYS ? PMM_MAX_PHYS : (uint32_t)top;
        if (e->addr < PMM_MAX_PHYS) {
          uint32_t a = (uint32_t)e->addr;
          uint32_t l = e->len > (PMM_MAX_PHYS - a) ? (PMM_MAX_PHYS - a) : (uint32_t)e->len;
          mark_range(a, l, 0);
        }
      }
      off += size + 4;
    }
    /* re-reserve kernel image + low memory after freeing usable RAM */
    mark_range(0, 0x100000u, 1);
    mark_range(kstart, kend - kstart, 1);
    /* the multiboot info struct itself (a few hundred bytes) */
    mark_range((uint32_t)(uintptr_t)mb, PMM_PAGE_SIZE, 1);
  }
  if (!have_map) {
    KLOG_WARN("no multiboot mmap; assuming RAM [1MiB,32MiB) fallback");
    mark_range(0x100000u, 32u * 1024u * 1024u - 0x100000u, 0);
    mark_range(kstart, kend - kstart, 1);
    mark_range(0, 0x100000u, 1);
    phys_highest = 32u * 1024u * 1024u;
  }
  if (phys_highest > PMM_MAX_PHYS) phys_highest = PMM_MAX_PHYS;
  uint32_t count = 0;
  for (uint32_t i = 0; i < FRAME_COUNT; i++)
    if (!frame_used(i)) count++;
  free_bytes_cache = count * PMM_PAGE_SIZE;
}

uint32_t pmm_total_bytes(void) { return phys_highest; }
uint32_t pmm_free_bytes(void) { return free_bytes_cache; }
uint32_t pmm_highest_addr(void) { return phys_highest; }

uint32_t pmm_alloc_frames(uint32_t n) {
  if (n == 0) return 0;
  uint32_t run = 0;
  uint32_t frames = phys_highest / PMM_PAGE_SIZE;
  for (uint32_t i = 0; i < frames; i++) {
    if (!frame_used(i)) {
      run++;
      if (run == n) {
        uint32_t start = i + 1 - n;
        for (uint32_t j = start; j <= i; j++) frame_set(j);
        free_bytes_cache -= n * PMM_PAGE_SIZE;
        return start * PMM_PAGE_SIZE;
      }
    } else {
      run = 0;
    }
  }
  return 0;
}

uint32_t pmm_alloc_frame(void) { return pmm_alloc_frames(1); }

int pmm_free_frames(uint32_t addr, uint32_t n) {
  if ((addr & (PMM_PAGE_SIZE - 1)) != 0) return -1;
  uint32_t start = addr / PMM_PAGE_SIZE;
  for (uint32_t i = start; i < start + n && i < FRAME_COUNT; i++) {
    frame_clear(i);
    free_bytes_cache += PMM_PAGE_SIZE;
  }
  return 0;
}
