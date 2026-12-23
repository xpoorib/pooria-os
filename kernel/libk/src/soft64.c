/* Software 64-bit integer helpers for the 32-bit kernel.
 *
 * A hosted -m32 build normally gets these from libgcc (which needs
 * gcc-multilib installed); POORIA OS links no libgcc so the kernel
 * stays buildable with a bare cross compiler.  Only __i386__ builds
 * compile this file.  All arithmetic is done on 32-bit halves so the
 * file never recurses into itself; division is bitwise long division
 * with a 65-bit remainder.
 */
#if defined(__i386__)

#include <stdint.h>
#include <stddef.h>

typedef struct { uint32_t lo, hi; } U64;

static U64 u64_make(uint32_t lo, uint32_t hi) { U64 r; r.lo = lo; r.hi = hi; return r; }
static U64 u64_from(uint64_t v) { U64 r; r.lo = (uint32_t)v; r.hi = (uint32_t)(v >> 32); return r; }
static uint64_t u64_to(U64 v) { return ((uint64_t)v.hi << 32) | (uint64_t)v.lo; }

static int u64_cmp(U64 a, U64 b) {
  if (a.hi != b.hi) return a.hi < b.hi ? -1 : 1;
  if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
  return 0;
}
static U64 u64_add(U64 a, U64 b) {
  uint32_t lo = a.lo + b.lo;
  uint32_t carry = (lo < a.lo) ? 1u : 0u;
  return u64_make(lo, a.hi + b.hi + carry);
}
static U64 u64_sub(U64 a, U64 b) {
  uint32_t lo = a.lo - b.lo;
  uint32_t borrow = (lo > a.lo) ? 1u : 0u;
  return u64_make(lo, a.hi - b.hi - borrow);
}
static U64 u64_neg(U64 a) {
  U64 z = u64_make(0, 0);
  return u64_add(u64_make(~a.lo, ~a.hi), u64_make(1, 0));
  (void)z;
}
static int u64_is_zero(U64 a) { return a.lo == 0 && a.hi == 0; }
static int u64_bit(U64 a, int i) {
  if (i < 32) return (int)((a.lo >> i) & 1u);
  return (int)((a.hi >> (i - 32)) & 1u);
}
static void u64_set_bit(U64 *a, int i) {
  if (i < 32) a->lo |= (1u << i);
  else a->hi |= (1u << (i - 32));
}

/* 65-bit remainder used by division */
typedef struct { U64 v; uint32_t carry; } U65;
static int u65_ge_u64(U65 a, U64 b) {
  if (a.carry) return 1;
  return u64_cmp(a.v, b) >= 0;
}
static U65 u65_sub_u64(U65 a, U64 b) {
  U64 r = u64_sub(a.v, b);
  U65 out;
  out.v = r;
  out.carry = a.carry - (u64_cmp(a.v, b) < 0 ? 1u : 0u);
  return out;
}
static void u65_shl1(U65 *a, int bit) {
  uint32_t new_carry = a->v.hi >> 31;
  a->v.hi = (a->v.hi << 1) | (a->v.lo >> 31);
  a->v.lo = (a->v.lo << 1) | (uint32_t)bit;
  a->carry = new_carry;
}

static void udivmod(U64 a, U64 b, U64 *q_out, U64 *r_out) {
  U64 q = u64_make(0, 0);
  U65 r;
  r.v = u64_make(0, 0);
  r.carry = 0;
  for (int i = 63; i >= 0; i--) {
    u65_shl1(&r, u64_bit(a, i));
    if (u65_ge_u64(r, b)) {
      r = u65_sub_u64(r, b);
      u64_set_bit(&q, i);
    }
  }
  *q_out = q;
  *r_out = r.v;
}

/* ---- mul --------------------------------------------------------------- */
uint64_t __muldi3(uint64_t a, uint64_t b) {
  U64 x = u64_from(a), y = u64_from(b);
  uint64_t t0 = (uint64_t)x.lo * (uint64_t)y.lo;
  uint64_t t1 = (uint64_t)x.lo * (uint64_t)y.hi;
  uint64_t t2 = (uint64_t)x.hi * (uint64_t)y.lo;
  uint64_t mid = (t1 & 0xffffffffULL) + (t2 & 0xffffffffULL) + (t0 >> 32);
  uint32_t lo = (uint32_t)t0;
  uint32_t hi = (uint32_t)mid + (uint32_t)(t1 >> 32) + (uint32_t)(t2 >> 32);
  return u64_to(u64_make(lo, hi));
}

/* ---- division ---------------------------------------------------------- */
uint64_t __udivdi3(uint64_t a, uint64_t b) {
  U64 q, r;
  if (u64_is_zero(u64_from(b))) return 0; /* kernel: UB guard, callers check */
  udivmod(u64_from(a), u64_from(b), &q, &r);
  return u64_to(q);
}
uint64_t __umoddi3(uint64_t a, uint64_t b) {
  U64 q, r;
  if (u64_is_zero(u64_from(b))) return 0;
  udivmod(u64_from(a), u64_from(b), &q, &r);
  return u64_to(r);
}
/* Combined unsigned divmod (gcc emits this when both results are used). */
uint64_t __udivmoddi4(uint64_t a, uint64_t b, uint64_t *r_out) {
  U64 q, r;
  if (u64_is_zero(u64_from(b))) { if (r_out) *r_out = 0; return 0; }
  udivmod(u64_from(a), u64_from(b), &q, &r);
  if (r_out) *r_out = u64_to(r);
  return u64_to(q);
}

static int64_t divmod_signed(int64_t a, int64_t b, int want_mod) {
  U64 ua = u64_from((uint64_t)a);
  U64 ub = u64_from((uint64_t)b);
  int neg_a = (int32_t)ua.hi < 0;
  int neg_b = (int32_t)ub.hi < 0;
  if (neg_a) ua = u64_neg(ua);
  if (neg_b) ub = u64_neg(ub);
  U64 q, r;
  udivmod(ua, ub, &q, &r);
  if (want_mod) {
    if (neg_a) r = u64_neg(r);
    return (int64_t)u64_to(r);
  }
  if (neg_a != neg_b) q = u64_neg(q);
  return (int64_t)u64_to(q);
}

int64_t __divdi3(int64_t a, int64_t b) {
  if (b == 0) return 0;
  return divmod_signed(a, b, 0);
}
int64_t __moddi3(int64_t a, int64_t b) {
  if (b == 0) return 0;
  return divmod_signed(a, b, 1);
}

/* ---- shifts ------------------------------------------------------------ */
uint64_t __ashldi3(uint64_t a, int count) {
  U64 v = u64_from(a);
  count &= 63;
  if (count == 0) return a;
  if (count < 32) return u64_to(u64_make(v.lo << count, (v.hi << count) | (v.lo >> (32 - count))));
  return u64_to(u64_make(0, v.lo << (count - 32)));
}
uint64_t __lshrdi3(uint64_t a, int count) {
  U64 v = u64_from(a);
  count &= 63;
  if (count == 0) return a;
  if (count < 32) return u64_to(u64_make((v.lo >> count) | (v.hi << (32 - count)), v.hi >> count));
  return u64_to(u64_make(v.hi >> (count - 32), 0));
}
int64_t __ashrdi3(int64_t a, int count) {
  U64 v = u64_from((uint64_t)a);
  int neg = (int32_t)v.hi < 0;
  count &= 63;
  if (count == 0) return a;
  U64 r;
  if (count < 32) {
    r = u64_make((v.lo >> count) | (v.hi << (32 - count)), v.hi >> count);
    if (neg) r.hi |= (0xffffffffu << (32 - count));
  } else {
    r = u64_make(v.hi >> (count - 32), neg ? 0xffffffffu : 0u);
    if (neg && count > 32) r.lo |= (0xffffffffu << (32 - (count - 32)));
  }
  return (int64_t)u64_to(r);
}

/* ---- compares / neg ---------------------------------------------------- */
int __ucmpdi2(uint64_t a, uint64_t b) { return u64_cmp(u64_from(a), u64_from(b)); }
int __cmpdi2(int64_t a, int64_t b) {
  U64 x = u64_from((uint64_t)a), y = u64_from((uint64_t)b);
  int32_t xh = (int32_t)x.hi, yh = (int32_t)y.hi;
  if (xh != yh) return xh < yh ? -1 : 1;
  if (x.lo != y.lo) return x.lo < y.lo ? -1 : 1;
  return 0;
}
uint64_t __negdi2(uint64_t a) { return u64_to(u64_neg(u64_from(a))); }

int __clzdi2(uint64_t a) {
  U64 v = u64_from(a);
  if (v.hi) {
    int n = 0;
    uint32_t x = v.hi;
    while ((x & 0x80000000u) == 0) { n++; x <<= 1; }
    return n;
  }
  if (v.lo == 0) return 64;
  {
    int n = 32;
    uint32_t x = v.lo;
    while ((x & 0x80000000u) == 0) { n++; x <<= 1; }
    return n;
  }
}
int __ctzdi2(uint64_t a) {
  U64 v = u64_from(a);
  if (v.lo) {
    int n = 0;
    uint32_t x = v.lo;
    while ((x & 1u) == 0) { n++; x >>= 1; }
    return n;
  }
  if (v.hi == 0) return 64;
  {
    int n = 32;
    uint32_t x = v.hi;
    while ((x & 1u) == 0) { n++; x >>= 1; }
    return n;
  }
}

/* ---- float <-> int conversions (x87) ----------------------------------- */
static int64_t fistpll_from_double(double x) {
  int64_t r;
  __asm__ volatile ("fldl %1\n\tfistpll %0" : "=m"(r) : "m"(x));
  return r;
}
static double fildll_to_double(int64_t x) {
  double r;
  __asm__ volatile ("fildll %1\n\tfstpl %0" : "=m"(r) : "m"(x));
  return r;
}

static double u32_to_double(uint32_t v) {
  int32_t s = (int32_t)v;
  double d = (double)s; /* 32-bit conversion: inline fildl */
  if (s < 0) d += 4294967296.0;
  return d;
}
static double u64_to_double(uint64_t v) {
  U64 x = u64_from(v);
  return u32_to_double(x.lo) + u32_to_double(x.hi) * 4294967296.0;
}

int64_t __fixdfdi(double x) {
  if (x != x) return 0;
  if (x >= 9223372036854775808.0) return (int64_t)0x7fffffffffffffffULL;
  if (x <= -9223372036854775808.0) return (int64_t)0x8000000000000000ULL;
  return fistpll_from_double(x);
}
int64_t __fixsfdi(float x) { return __fixdfdi((double)x); }
uint64_t __fixunsdfdi(double x) {
  if (x != x || x <= 0.0) return 0;
  if (x >= 18446744073709551616.0) return ~(uint64_t)0;
  if (x < 9223372036854775808.0) return (uint64_t)fistpll_from_double(x);
  /* in [2^63, 2^64): split off the top bit chunk */
  double hi_part = x - 9223372036854775808.0; /* < 2^63 */
  uint64_t hi = (uint64_t)fistpll_from_double(hi_part);
  return hi | (1ULL << 63);
}
uint64_t __fixunssfdi(float x) { return __fixunsdfdi((double)x); }

double __floatdidf(int64_t x) {
  return fildll_to_double(x);
}
double __floatunsdidf(uint64_t x) { return u64_to_double(x); }
double __extendsfdf2(float x) { return (double)x; }
float __truncdfsf2(double x) { return (float)x; }

#endif /* __i386__ */
