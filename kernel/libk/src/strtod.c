/* Exactly-rounded strtod() for the freestanding kernel.
 *
 * The vendored VM formats Num values with fmt_num() (value.c), which
 * trims %.17g output by checking that strtod() parses the shorter
 * candidate back to the identical double.  That only reproduces the
 * hosted (glibc) output when strtod is correctly rounded -- an
 * approximate parser (e.g. accumulating in long double and scaling
 * by repeated division by 10) lands 1 ulp away often enough to break
 * sqrt(2) -> "1.4142135623731".
 *
 * Method: parse the decimal (or hex) input into an exact rational
 * num/den * 2^extra using base-2^32 bignums, find the binary
 * exponent, then compute the 53-bit mantissa by exact bignum
 * division with round-half-to-even on the exact remainder.  Inputs
 * with more than MAXSIG significant digits have the excess folded
 * in as a sticky bound (error far below 1 double ulp for any input
 * that fits the buffers); all realistic inputs (<= 767 significant
 * digits determine a binary64 value) are exact.
 */
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

/* ---- minimal bignum: little-endian base-2^32 limbs --------------------- */

#define BN_MAX 560 /* 17920 bits ~ 5390 decimal digits of headroom */
typedef struct {
  uint32_t w[BN_MAX];
  int n; /* limbs in use; 0 == value zero */
} BN;

static void bn_zero(BN *a) { a->n = 0; }

static void bn_norm(BN *a) {
  while (a->n > 0 && a->w[a->n - 1] == 0) a->n--;
}

static void bn_mul_small(BN *a, uint32_t m) {
  uint64_t carry = 0;
  for (int i = 0; i < a->n; i++) {
    uint64_t cur = (uint64_t)a->w[i] * m + carry;
    a->w[i] = (uint32_t)cur;
    carry = cur >> 32;
  }
  while (carry && a->n < BN_MAX) {
    a->w[a->n++] = (uint32_t)carry;
    carry >>= 32;
  }
}

static void bn_add_small(BN *a, uint32_t v) {
  uint64_t carry = v;
  int i = 0;
  while (carry) {
    if (i >= a->n) {
      if (a->n >= BN_MAX) return;
      a->w[a->n++] = 0;
    }
    uint64_t cur = (uint64_t)a->w[i] + carry;
    a->w[i] = (uint32_t)cur;
    carry = cur >> 32;
    i++;
  }
}

/* a *= 10^k (k >= 0), in chunks of 10^9 to bound iterations */
static void bn_mul_pow10(BN *a, int k) {
  while (k >= 9) {
    bn_mul_small(a, 1000000000u);
    k -= 9;
  }
  if (k > 0) {
    uint32_t m = 1;
    while (k--) m *= 10u;
    bn_mul_small(a, m);
  }
}

static int bn_bitlen(const BN *a) {
  if (a->n == 0) return 0;
  uint32_t top = a->w[a->n - 1];
  int bits = (a->n - 1) * 32;
  while (top) {
    bits++;
    top >>= 1;
  }
  return bits;
}

/* out = a << shift (shift >= 0); out must not alias a */
static void bn_shl(const BN *a, int shift, BN *out) {
  int limbs = shift / 32;
  int bits = shift % 32;
  int n = a->n + limbs + 1;
  if (n > BN_MAX) n = BN_MAX;
  for (int i = 0; i < n; i++) out->w[i] = 0;
  for (int i = 0; i < a->n; i++) {
    int d = i + limbs;
    if (d >= BN_MAX) break;
    uint64_t v = (uint64_t)a->w[i] << bits;
    out->w[d] |= (uint32_t)v;
    if (bits && d + 1 < BN_MAX) out->w[d + 1] |= (uint32_t)(v >> 32);
  }
  out->n = n;
  bn_norm(out);
}

static int bn_cmp(const BN *a, const BN *b) {
  if (a->n != b->n) return a->n < b->n ? -1 : 1;
  for (int i = a->n - 1; i >= 0; i--) {
    if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
  }
  return 0;
}

/* a -= b (requires a >= b) */
static void bn_sub(BN *a, const BN *b) {
  uint64_t borrow = 0;
  for (int i = 0; i < a->n; i++) {
    uint64_t sub = (i < b->n ? b->w[i] : 0) + borrow;
    uint64_t cur = a->w[i];
    a->w[i] = (uint32_t)(cur - sub);
    borrow = (cur < sub) ? 1 : 0;
  }
  bn_norm(a);
}

/* q = round_half_even(num * 2^shift / den), computed exactly.
 * Caller guarantees the result fits in 64 bits. */
static uint64_t bn_div_round(const BN *num, const BN *den, int shift) {
  BN a, b, tmp;
  if (shift >= 0) {
    bn_shl(num, shift, &a);
    b = *den;
  } else {
    a = *num;
    bn_shl(den, -shift, &b);
  }
  uint64_t q = 0;
  int top = bn_bitlen(&a) - bn_bitlen(&b);
  for (int i = top; i >= 0; i--) {
    bn_shl(&b, i, &tmp);
    if (bn_cmp(&tmp, &a) <= 0) {
      bn_sub(&a, &tmp);
      if (i < 64) q |= 1ULL << i;
    }
  }
  /* a = remainder; compare 2*a with b */
  BN twice;
  bn_shl(&a, 1, &twice);
  int c = bn_cmp(&twice, &b);
  if (c > 0 || (c == 0 && (q & 1ULL))) q++;
  return q;
}

/* Convert exact rational num/den * 2^extra to double (with sign). */
static double bn_to_double(const BN *num, const BN *den, int extra, int neg) {
  union {
    uint64_t u;
    double d;
  } v;
  if (num->n == 0) {
    v.u = neg ? (1ULL << 63) : 0;
    return v.d;
  }
  int ln = bn_bitlen(num);
  int ld = bn_bitlen(den);
  int ebase = ln - ld; /* value/2^extra in [2^(ebase-1), 2^(ebase+1)) */
  /* ebase -= (value < 2^ebase) ? 1 : 0 */
  {
    BN t;
    if (ebase >= 0) {
      bn_shl(den, ebase, &t);
      if (bn_cmp(num, &t) < 0) ebase--;
    } else {
      bn_shl(num, -ebase, &t);
      if (bn_cmp(&t, den) < 0) ebase--;
    }
  }
  int e = ebase + extra;
  uint64_t frac_exp;
  uint64_t mant;
  if (e >= -1022) {
    /* normal: 53-bit mantissa, q = round(value * 2^(52-e)) */
    uint64_t q = bn_div_round(num, den, 52 - ebase);
    if (q >= (1ULL << 53)) {
      q >>= 1;
      e++;
    }
    if (e > 1023) {
      v.u = (neg ? 0x8000000000000000ULL : 0ULL) | 0x7FF0000000000000ULL;
      return v.d;
    }
    frac_exp = (uint64_t)(e + 1023) << 52;
    mant = q & ((1ULL << 52) - 1);
  } else {
    /* subnormal: q = round(value * 2^1074), implicit bit 0 */
    uint64_t q = bn_div_round(num, den, 1074 + extra);
    if (q >= (1ULL << 52)) {
      /* rounded up to the smallest normal */
      frac_exp = 1ULL << 52;
      mant = 0;
    } else {
      frac_exp = 0;
      mant = q;
    }
  }
  v.u = (neg ? 0x8000000000000000ULL : 0ULL) | frac_exp | mant;
  return v.d;
}

/* ---- parsing ------------------------------------------------------------ */

static int is_ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}
static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

#define MAXSIG 1100 /* significant digits kept exactly */

double strtod(const char *s, char **endptr) {
  const char *p = s;
  while (is_ws(*p)) p++;
  int neg = 0;
  if (*p == '+' || *p == '-') {
    neg = (*p == '-');
    p++;
  }
  /* inf / nan words (case-insensitive), as in the hosted C library */
  {
    char low[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 8; i++) {
      char c = p[i];
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      low[i] = c;
    }
    union {
      uint64_t u;
      double d;
    } v;
    if (low[0] == 'i' && low[1] == 'n' && low[2] == 'f') {
      const char *e = p + 3;
      if (low[3] == 'i' && low[4] == 'n' && low[5] == 'i' && low[6] == 't' &&
          low[7] == 'y')
        e = p + 8; /* "infinity" */
      if (endptr) *endptr = (char *)e;
      v.u = (neg ? 0x8000000000000000ULL : 0ULL) | 0x7FF0000000000000ULL;
      return v.d;
    }
    if (low[0] == 'n' && low[1] == 'a' && low[2] == 'n') {
      /* optional "(...)" payload: consumed by glibc; accept simply */
      const char *e = p + 3;
      if (*e == '(') {
        const char *q = e + 1;
        while (*q && *q != ')' && *q != '\n') q++;
        if (*q == ')') e = q + 1;
      }
      if (endptr) *endptr = (char *)e;
      v.u = 0x7FF8000000000000ULL | (neg ? (1ULL << 63) : 0);
      return v.d;
    }
  }

  BN num, den;
  bn_zero(&num);
  bn_zero(&den);
  den.w[0] = 1;
  den.n = 1;

  /* ---- hex float: 0x<hex>[.<hex>][p<dec>] ---- */
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') &&
      (hexval(p[2]) >= 0 || (p[2] == '.' && hexval(p[3]) >= 0))) {
    const char *q = p + 2;
    int any = 0, frac_digits = 0, sig = 0, dropped = 0, sticky = 0;
    while (hexval(*q) >= 0) {
      int hv = hexval(*q);
      if (sig < MAXSIG) {
        bn_mul_small(&num, 16);
        bn_add_small(&num, (uint32_t)hv);
        if (num.n) sig++;
      } else {
        dropped++;
        if (hv) sticky = 1;
      }
      q++;
      any = 1;
    }
    if (*q == '.') {
      q++;
      while (hexval(*q) >= 0) {
        int hv = hexval(*q);
        if (sig < MAXSIG) {
          bn_mul_small(&num, 16);
          bn_add_small(&num, (uint32_t)hv);
          if (num.n) sig++;
        } else {
          dropped++;
          if (hv) sticky = 1;
        }
        q++;
        any = 1;
        frac_digits++;
      }
    }
    if (!any) { /* cannot happen given the guard above */
      if (endptr) *endptr = (char *)s;
      return 0.0;
    }
    int pexp = 0;
    if (*q == 'p' || *q == 'P') {
      const char *r = q + 1;
      int eneg = 0;
      if (*r == '+' || *r == '-') {
        eneg = (*r == '-');
        r++;
      }
      if (*r >= '0' && *r <= '9') {
        int ev = 0;
        while (*r >= '0' && *r <= '9') {
          if (ev < 1000000) ev = ev * 10 + (*r - '0');
          r++;
        }
        pexp = eneg ? -ev : ev;
        q = r;
      }
    }
    if (endptr) *endptr = (char *)q;
    if (num.n == 0) return neg ? -0.0 : 0.0;
    /* dropped low hex digits: scale back up (sticky bound) */
    int extra = pexp - 4 * frac_digits + 4 * dropped;
    if (dropped) {
      for (int i = 0; i < dropped; i++) bn_mul_small(&num, 16);
      if (sticky) bn_add_small(&num, 1);
    }
    return bn_to_double(&num, &den, extra, neg);
  }

  /* ---- decimal: [digits][.digits][e<dec>] ---- */
  {
    const char *q = p;
    int any = 0, frac_digits = 0, sig = 0;
    int dropped = 0, sticky = 0;
    int seen_nonzero = 0;
    while (*q >= '0' && *q <= '9') {
      int d = *q - '0';
      if (d) seen_nonzero = 1;
      if (seen_nonzero) {
        if (sig < MAXSIG) {
          bn_mul_small(&num, 10);
          bn_add_small(&num, (uint32_t)d);
          sig++;
        } else {
          dropped++;
          if (d) sticky = 1;
        }
      }
      q++;
      any = 1;
    }
    if (*q == '.') {
      q++;
      while (*q >= '0' && *q <= '9') {
        int d = *q - '0';
        if (d) seen_nonzero = 1;
        if (seen_nonzero || sig == 0) {
          /* leading fractional zeros count in frac_digits but not sig */
          if (seen_nonzero && sig < MAXSIG) {
            bn_mul_small(&num, 10);
            bn_add_small(&num, (uint32_t)d);
            sig++;
          } else if (seen_nonzero) {
            dropped++;
            if (d) sticky = 1;
          }
        }
        q++;
        any = 1;
        frac_digits++;
      }
    }
    if (!any || num.n == 0) {
      /* No digits at all, or a zero mantissa ("0", "0.0e99"): the
       * exponent part is still consumed by strtod for "0.0e1". */
      if (!any) {
        if (endptr) *endptr = (char *)s;
        return 0.0;
      }
    }
    int exp10 = -frac_digits;
    if (*q == 'e' || *q == 'E') {
      const char *r = q + 1;
      int eneg = 0;
      if (*r == '+' || *r == '-') {
        eneg = (*r == '-');
        r++;
      }
      if (*r >= '0' && *r <= '9') {
        int ev = 0;
        while (*r >= '0' && *r <= '9') {
          if (ev < 1000000) ev = ev * 10 + (*r - '0');
          r++;
        }
        exp10 += eneg ? -ev : ev;
        q = r;
      }
    }
    if (endptr) *endptr = (char *)q;
    if (num.n == 0) return neg ? -0.0 : 0.0;

    /* value = num * 10^exp10, with `dropped` low digits folded back */
    if (dropped) {
      bn_mul_pow10(&num, dropped);
      if (sticky) {
        /* add (10^dropped - 1): the true tail is in [1, 10^dropped) */
        BN tail;
        bn_zero(&tail);
        tail.w[0] = 1;
        tail.n = 1;
        bn_mul_pow10(&tail, dropped);
        /* tail -= 1 */
        int i = 0;
        while (i < tail.n && tail.w[i] == 0) {
          tail.w[i] = 0xFFFFFFFFu;
          i++;
        }
        if (i < tail.n) tail.w[i]--;
        bn_norm(&tail);
        /* num += tail */
        uint64_t carry = 0;
        int j = 0;
        while (j < tail.n || carry) {
          if (j >= num.n) {
            if (num.n >= BN_MAX) break;
            num.w[num.n++] = 0;
          }
          uint64_t cur = (uint64_t)num.w[j] + (j < tail.n ? tail.w[j] : 0) + carry;
          num.w[j] = (uint32_t)cur;
          carry = cur >> 32;
          j++;
        }
      }
      /* num now holds kept*10^dropped (+tail); exp10 (= exp - frac)
       * is unchanged because frac_digits counted dropped digits too */
    }
    if (exp10 >= 0) {
      if (exp10 > 4000) {
        union {
          uint64_t u;
          double d;
        } v;
        v.u = (neg ? 0x8000000000000000ULL : 0ULL) | 0x7FF0000000000000ULL;
        return v.d;
      }
      bn_mul_pow10(&num, exp10);
    } else {
      if (exp10 < -4500) return neg ? -0.0 : 0.0;
      bn_mul_pow10(&den, -exp10);
    }
    return bn_to_double(&num, &den, 0, neg);
  }
}
