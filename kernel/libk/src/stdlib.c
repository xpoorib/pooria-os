/* Freestanding stdlib subset ("klibk").
 * Allocation is provided by the kernel heap (heap.h); exit() ends the
 * system via the platform hook.  strtod()/atof() live in strtod.c
 * (exactly rounded; the VM's float formatter depends on it). */
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include "kplatform.h"
#include "heap.h"

void *malloc(size_t size) { return kmalloc(size); }
void *calloc(size_t nmemb, size_t size) { return kcalloc(nmemb, size); }
void *realloc(void *ptr, size_t size) { return krealloc(ptr, size); }
void free(void *ptr) { kfree(ptr); }

void exit(int status) {
  kplat_exit(status);
  __builtin_unreachable();
}

void abort(void) {
  kplat_panic("abort() called");
  __builtin_unreachable();
}

static int is_space_c(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}
static int digit_val(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'z') return c - 'a' + 10;
  if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
  return -1;
}

static unsigned long long strtoull_internal(const char *s, char **endptr, int base, int *negative) {
  const char *p = s;
  while (is_space_c(*p)) p++;
  int neg = 0;
  if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
  if (base == 0 || base == 16) {
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
      /* only treat as hex when a hex digit follows */
      if (digit_val((unsigned char)p[2]) >= 0 && digit_val((unsigned char)p[2]) < (base == 0 ? 16 : base)) {
        p += 2;
        if (base == 0) base = 16;
      }
    }
    if (base == 0) base = 8;
  }
  if (base < 2 || base > 36) { if (endptr) *endptr = (char *)s; *negative = 0; return 0; }
  unsigned long long v = 0;
  int any = 0, overflow = 0;
  for (;;) {
    int d = (*p) ? digit_val((unsigned char)*p) : -1;
    if (d < 0 || d >= base) break;
    any = 1;
    if (!overflow) {
      if (v > (ULLONG_MAX - (unsigned long long)d) / (unsigned long long)base) overflow = 1;
      else v = v * (unsigned long long)base + (unsigned long long)d;
    }
    p++;
  }
  if (!any) {
    if (endptr) *endptr = (char *)s;
    *negative = 0;
    return 0;
  }
  if (endptr) *endptr = (char *)p;
  *negative = neg;
  if (overflow) { errno = 34; /* ERANGE */ return ULLONG_MAX; }
  return v;
}

unsigned long long strtoull(const char *s, char **endptr, int base) {
  int neg = 0;
  unsigned long long v = strtoull_internal(s, endptr, base, &neg);
  if (neg && v != ULLONG_MAX) v = ~v + 1ULL;
  return v;
}

unsigned long strtoul(const char *s, char **endptr, int base) {
  int neg = 0;
  unsigned long long v = strtoull_internal(s, endptr, base, &neg);
  if (v > (unsigned long long)ULONG_MAX) { errno = 34; v = ULONG_MAX; }
  long result = (long)v;
  if (neg) result = -result;
  return (unsigned long)result;
}

long long strtoll(const char *s, char **endptr, int base) {
  int neg = 0;
  unsigned long long limit = neg ? 0 : (unsigned long long)LLONG_MAX;
  (void)limit;
  unsigned long long v = strtoull_internal(s, endptr, base, &neg);
  const unsigned long long pos_lim = (unsigned long long)LLONG_MAX;
  const unsigned long long neg_lim = pos_lim + 1ULL;
  if (!neg && v > pos_lim) { errno = 34; return LLONG_MAX; }
  if (neg && v > neg_lim) { errno = 34; return LLONG_MIN; }
  if (neg) {
    if (v == neg_lim) return LLONG_MIN;
    return -(long long)v;
  }
  return (long long)v;
}

long strtol(const char *s, char **endptr, int base) {
  long long v = strtoll(s, endptr, base);
  if (v > LONG_MAX) { errno = 34; return LONG_MAX; }
  if (v < LONG_MIN) { errno = 34; return LONG_MIN; }
  return (long)v;
}

int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }
long long atoll(const char *s) { return strtoll(s, NULL, 10); }

double atof(const char *s) { return strtod(s, NULL); }

static unsigned int rand_state = 1;
int rand(void) {
  /* xorshift32; the sequence is klibk's own, not glibc's. */
  unsigned int x = rand_state ? rand_state : 1;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rand_state = x;
  return (int)(x & 0x7fffffffu);
}
void srand(unsigned int seed) { rand_state = seed ? seed : 1; }

char *getenv(const char *name) {
  (void)name;
  /* No environment in a freestanding kernel (vendor vm.c only probes
   * POR_GC_STRESS, which therefore stays off; see audit). */
  return NULL;
}

int system(const char *command) {
  (void)command;
  return -1;
}

int abs(int j) { return j < 0 ? -j : j; }
long labs(long j) { return j < 0 ? -j : j; }
long long llabs(long long j) { return j < 0 ? -j : j; }

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *)) {
  const unsigned char *b = (const unsigned char *)base;
  size_t lo = 0, hi = nmemb;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int c = compar(key, b + mid * size);
    if (c < 0) hi = mid;
    else if (c > 0) lo = mid + 1;
    else return (void *)(b + mid * size);
  }
  return NULL;
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *)) {
  /* Shell-leaning insertion sort via element swaps through memmove
   * using a static scratch element is avoided: use insertion sort
   * with a small on-stack buffer capped element size fallback.
   * POORIA OS uses qsort only for tiny name lists in ramfs; the
   * generic path below uses memcpy swaps on the fly. */
  unsigned char *b = (unsigned char *)base;
  /* Insertion sort: shift elements using memmove of whole records. */
  for (size_t i = 1; i < nmemb; i++) {
    /* find insertion point in [0,i) */
    size_t lo = 0, hi = i;
    while (lo < hi) {
      size_t mid = lo + (hi - lo) / 2;
      if (compar(b + mid * size, b + i * size) <= 0) lo = mid + 1;
      else hi = mid;
    }
    if (lo < i) {
      /* rotate element i into lo: save it in a heap scratch */
      unsigned char *tmp = (unsigned char *)malloc(size ? size : 1);
      if (!tmp) return;
      memcpy(tmp, b + i * size, size);
      memmove(b + (lo + 1) * size, b + lo * size, (i - lo) * size);
      memcpy(b + lo * size, tmp, size);
      free(tmp);
    }
  }
}
