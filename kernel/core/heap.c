/* Boundary-tag heap allocator.
 *
 * Layout per block: 32-byte header, user payload, 16-byte footer.
 * The footer mirrors size+magic so free() can find and coalesce with
 * the physically previous block.  Free blocks are threaded on a
 * doubly-linked list (LIFO).  Allocation is first-fit with splitting;
 * realloc grows in place into a following free block when possible
 * and splits oversized remainders, so the VM's grow-doubling arrays
 * (operand stack, frames, lists) behave reasonably.
 *
 * Corruption (bad magic, double free, misaligned pointer) is a
 * kernel panic via kplat_panic -- there is no safe recovery here.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "heap.h"
#include "kplatform.h"

#define HEAP_MAGIC 0xB10C4A55u
#define HDR_SIZE 32u
#define FTR_SIZE 16u
#define MIN_BLOCK 64u
#define ALIGN 16u

typedef struct Block Block;
struct Block {
  size_t size;            /* total block bytes, header..footer */
  uint32_t magic;
  uint32_t is_free;
  Block *next_free;
  Block *prev_free;
};

static Block *heap_head_free;
static size_t heap_total;
static unsigned char *heap_base_for_check;
static uintptr_t heap_end_addr;
static int prev_block_is_wellformed(Block *b);

static size_t align_up(size_t n, size_t a) { return (n + a - 1) & ~(a - 1); }

static void put_footer(Block *b) {
  uintptr_t f = (uintptr_t)b + b->size - FTR_SIZE;
  *(size_t *)f = b->size;
  *(uint32_t *)(f + sizeof(size_t)) = HEAP_MAGIC;
}

static int block_ok(Block *b) {
  return b->magic == HEAP_MAGIC && b->size >= MIN_BLOCK && (b->size % ALIGN) == 0;
}

static void heap_corrupt(const char *what) {
  kplat_panic(what);
}

static void fl_remove(Block *b) {
  if (b->prev_free) b->prev_free->next_free = b->next_free;
  else heap_head_free = b->next_free;
  if (b->next_free) b->next_free->prev_free = b->prev_free;
  b->next_free = NULL;
  b->prev_free = NULL;
}

static void fl_insert(Block *b) {
  b->prev_free = NULL;
  b->next_free = heap_head_free;
  if (heap_head_free) heap_head_free->prev_free = b;
  heap_head_free = b;
}

static Block *next_block(Block *b) {
  uintptr_t nxt = (uintptr_t)b + b->size;
  uintptr_t end = (uintptr_t)b + heap_total; /* caller keeps in range */
  (void)end;
  return (Block *)nxt;
}

static int has_next(Block *b) {
  return b->size > 0 && (uintptr_t)b + b->size + MIN_BLOCK <= heap_end_addr;
}

static Block *prev_block(Block *b) {
  uintptr_t f = (uintptr_t)b - FTR_SIZE;
  size_t psz = *(size_t *)f;
  uint32_t pm = *(uint32_t *)(f + sizeof(size_t));
  if (pm != HEAP_MAGIC || psz == 0 || (psz % ALIGN) != 0 || psz > (size_t)((uintptr_t)b - (uintptr_t)heap_base_for_check)) {
    heap_corrupt("heap: bad previous-block footer");
  }
  return (Block *)((uintptr_t)b - psz);
}

static void coalesce_free(Block *b) {
  /* merge with next physical block if free */
  if (has_next(b)) {
    Block *nb = next_block(b);
    if (block_ok(nb) && nb->is_free) {
      fl_remove(nb);
      b->size += nb->size;
      put_footer(b);
    }
  }
  /* merge with previous physical block if free */
  if ((uintptr_t)b != (uintptr_t)0 && prev_block_is_wellformed(b)) {
    Block *pb = prev_block(b);
    if (pb->is_free) {
      fl_remove(pb);
      pb->size += b->size;
      put_footer(pb);
      b = pb;
    }
  }
  b->is_free = 1;
  put_footer(b);
  fl_insert(b);
}

/* Check the footer before b without panicking in the common case
 * where b is the very first block: the first block has no previous
 * footer, and reading below the heap base would be wrong.  We track
 * the base instead. */
static int prev_block_is_wellformed(Block *b) {
  if ((unsigned char *)b <= heap_base_for_check) return 0;
  uintptr_t f = (uintptr_t)b - FTR_SIZE;
  if (*(uint32_t *)(f + sizeof(size_t)) != HEAP_MAGIC) return 0;
  return 1;
}

void kheap_init(void *base, size_t length) {
  heap_total = align_up(length, ALIGN);
  heap_base_for_check = (unsigned char *)base;
  heap_end_addr = (uintptr_t)base + heap_total;
  Block *b = (Block *)base;
  b->size = heap_total & ~(ALIGN - 1);
  b->magic = HEAP_MAGIC;
  b->is_free = 1;
  b->next_free = NULL;
  b->prev_free = NULL;
  put_footer(b);
  heap_head_free = b;
}

static void *block_user(Block *b) { return (void *)((uintptr_t)b + HDR_SIZE); }

void *kmalloc(size_t size) {
  if (size == 0) size = 1;
  if (size > heap_total) return NULL;
  size_t need = align_up(size + HDR_SIZE + FTR_SIZE, ALIGN);
  if (need < MIN_BLOCK) need = MIN_BLOCK;
  for (Block *b = heap_head_free; b; b = b->next_free) {
    if (!block_ok(b)) heap_corrupt("heap: corrupt free block header");
    if (b->size >= need) {
      fl_remove(b);
      if (b->size - need >= MIN_BLOCK) {
        Block *rest = (Block *)((uintptr_t)b + need);
        rest->size = b->size - need;
        rest->magic = HEAP_MAGIC;
        rest->is_free = 1;
        b->size = need;
        put_footer(b);
        put_footer(rest);
        fl_insert(rest);
      }
      b->is_free = 0;
      put_footer(b);
      return block_user(b);
    }
  }
  return NULL;
}

void *kcalloc(size_t nmemb, size_t size) {
  if (size != 0 && nmemb > ((size_t)-1) / size) return NULL;
  size_t total = nmemb * size;
  void *p = kmalloc(total ? total : 1);
  if (p && total) memset(p, 0, total);
  return p;
}

void kfree(void *ptr) {
  if (!ptr) return;
  Block *b = (Block *)((uintptr_t)ptr - HDR_SIZE);
  if ((uintptr_t)ptr % ALIGN != 0) heap_corrupt("heap: free of misaligned pointer");
  if (!block_ok(b)) heap_corrupt("heap: free of bad/corrupt pointer");
  if (b->is_free) heap_corrupt("heap: double free");
  memset(ptr, 0xDB, ((uintptr_t)b + b->size - FTR_SIZE) - (uintptr_t)ptr);
  coalesce_free(b);
}

void *krealloc(void *ptr, size_t size) {
  if (!ptr) return kmalloc(size);
  if (size == 0) { kfree(ptr); return kmalloc(1); }
  Block *b = (Block *)((uintptr_t)ptr - HDR_SIZE);
  if (!block_ok(b)) heap_corrupt("heap: realloc of bad pointer");
  if (b->is_free) heap_corrupt("heap: realloc of free block");
  size_t need = align_up(size + HDR_SIZE + FTR_SIZE, ALIGN);
  if (need < MIN_BLOCK) need = MIN_BLOCK;
  size_t user_cap = b->size - HDR_SIZE - FTR_SIZE;
  if (need <= b->size) {
    if (b->size - need >= MIN_BLOCK) {
      Block *rest = (Block *)((uintptr_t)b + need);
      rest->size = b->size - need;
      rest->magic = HEAP_MAGIC;
      rest->is_free = 1;
      b->size = need;
      put_footer(b);
      put_footer(rest);
      coalesce_free(rest);
    }
    return ptr;
  }
  /* grow in place into the next block if it is free and big enough */
  if (has_next(b)) {
    Block *nb = next_block(b);
    if (block_ok(nb) && nb->is_free && b->size + nb->size >= need) {
      fl_remove(nb);
      size_t total = b->size + nb->size;
      b->size = total;
      put_footer(b);
      if (total - need >= MIN_BLOCK) {
        Block *rest = (Block *)((uintptr_t)b + need);
        rest->size = total - need;
        rest->magic = HEAP_MAGIC;
        rest->is_free = 1;
        b->size = need;
        put_footer(b);
        put_footer(rest);
        coalesce_free(rest);
      }
      return ptr;
    }
  }
  void *np = kmalloc(size);
  if (!np) return NULL;
  size_t copy = user_cap < size ? user_cap : size;
  memcpy(np, ptr, copy);
  kfree(ptr);
  return np;
}

size_t kheap_free_bytes(void) {
  size_t total = 0;
  for (Block *b = heap_head_free; b; b = b->next_free)
    total += b->size - HDR_SIZE - FTR_SIZE;
  return total;
}

size_t kheap_largest_free(void) {
  size_t best = 0;
  for (Block *b = heap_head_free; b; b = b->next_free) {
    size_t u = b->size - HDR_SIZE - FTR_SIZE;
    if (u > best) best = u;
  }
  return best;
}

size_t kheap_total_bytes(void) { return heap_total; }
