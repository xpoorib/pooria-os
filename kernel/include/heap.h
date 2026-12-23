/* Kernel heap: boundary-tag first-fit allocator over a single region
 * carved from physical memory at boot (see kernel/core/heap.c).
 * Backs klibk malloc/calloc/realloc/free. */
#ifndef POORIA_HEAP_H
#define POORIA_HEAP_H

#include <stddef.h>

void kheap_init(void *base, size_t length);
void *kmalloc(size_t size);
void *kcalloc(size_t nmemb, size_t size);
void *krealloc(void *ptr, size_t size);
void kfree(void *ptr);
size_t kheap_free_bytes(void);
size_t kheap_largest_free(void);
size_t kheap_total_bytes(void);

#endif
