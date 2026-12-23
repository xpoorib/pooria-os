/* Virtual memory: two-level 32-bit paging.
 *
 * The first PMM_MAX_PHYS bytes (capped at 512 MiB) are identity mapped
 * at boot so the multiboot-loaded kernel, VGA, and heap are reachable
 * 1:1.  Beyond that, vmm_alloc_pages() carves virtual pages from a
 * high arena (0x40000000+) and backs them with fresh physical frames,
 * building page tables on demand from the PMM. */
#ifndef POORIA_VMM_H
#define POORIA_VMM_H

#include <stdint.h>
#include <stddef.h>

#define VMM_PAGE_PRESENT 0x001u
#define VMM_PAGE_WRITE   0x002u
#define VMM_PAGE_USER    0x004u

void vmm_init(void); /* build identity tables and enable paging */
int vmm_map_page(uint32_t virt, uint32_t phys, int flags);
int vmm_unmap_page(uint32_t virt);
/* Allocate `n` zeroed pages of virtual + physical memory. 0 on error. */
uint32_t vmm_alloc_pages(uint32_t n, int flags);
int vmm_free_pages(uint32_t virt, uint32_t n);
uint32_t vmm_virt_base(void);

#endif
