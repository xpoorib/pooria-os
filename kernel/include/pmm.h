/* Physical memory manager: bitmap over usable RAM from the Multiboot
 * memory map (with a conservative fallback when the map is absent). */
#ifndef POORIA_PMM_H
#define POORIA_PMM_H

#include <stdint.h>
#include <stddef.h>
#include "multiboot.h"

#define PMM_PAGE_SIZE 4096u
#define PMM_MAX_PHYS (512u * 1024u * 1024u) /* frames tracked: 512 MiB */

void pmm_init(const struct multiboot_info *mb);
uint32_t pmm_total_bytes(void);
uint32_t pmm_free_bytes(void);
/* Allocate a zeroed run of `n` contiguous frames; 0 on failure. */
uint32_t pmm_alloc_frames(uint32_t n);
uint32_t pmm_alloc_frame(void);
int pmm_free_frames(uint32_t addr, uint32_t n);
uint32_t pmm_highest_addr(void); /* end of usable/map-tracked memory */

#endif
