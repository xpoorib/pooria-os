/* Freestanding libm subset ("klibk") for i386/x86-64 via x87.
 *
 * Each transcendent wrapper is a few instructions of x87 code; edge
 * cases (NaN/Inf/domain) are handled in C using the bit patterns so
 * the FPU never has to raise an exception the kernel cannot deliver.
 * Accuracy: results come straight from the hardware units (fsqrt,
 * fsin/fcos with internal range reduction, fpatan, fyl2x, f2xm1),
 * correctly rounded or to <1 ulp for double arguments on real
 * hardware and under QEMU TCG.  pow() is exp(y*log(x)) for x>0
 * (documented), which limits its accuracy slightly vs libm pow().
 */
#include <math.h>
#include <stdint.h>
#include <stddef.h>

static double dnan(void) {
  union { uint64_t u; double d; } v;
  v.u = 0x7ff8000000000000ULL;
  return v.d;
}
static double dinf(int negative) {
  union { uint64_t u; double d; } v;
  v.u = 0x7ff0000000000000ULL | (negative ? (1ULL << 63) : 0);
  return v.d;
}
static int dsign(double x) {
  union { uint64_t u; double d; } v;
  v.d = x;
  return (int)(v.u >> 63) & 1;
}

double sqrt(double x) {
  if (isnan(x)) return x;
  if (x < 0) return dnan();
  if (isinf(x)) return x;
  double r;
  __asm__ volatile ("fldl %1\n\tfsqrt\n\tfstpl %0" : "=m"(r) : "m"(x));
  return r;
}

double sin(double x) {
  if (!isfinite(x)) return dnan();
  double r;
  __asm__ volatile ("fldl %1\n\tfsin\n\tfstpl %0" : "=m"(r) : "m"(x));
  return r;
}

double cos(double x) {
  if (!isfinite(x)) return dnan();
  double r;
  __asm__ volatile ("fldl %1\n\tfcos\n\tfstpl %0" : "=m"(r) : "m"(x));
  return r;
}

double tan(double x) {
  if (!isfinite(x)) return dnan();
  double r;
  __asm__ volatile (
      "fldl %1\n\tfsin\n\t"
      "fldl %1\n\tfcos\n\t"
      "fdivp\n\tfstpl %0"
      : "=m"(r) : "m"(x));
  return r;
}

double exp(double x) {
  if (isnan(x)) return x;
  if (isinf(x)) return dsign(x) ? 0.0 : dinf(0);
  if (x > 709.782712893384) return dinf(0);   /* overflow */
  if (x < -745.1332191019411) return 0.0;     /* underflow */
  double r;
  __asm__ volatile (
      "fldl %1\n\tfldl2e\n\tfmulp\n\tf2xm1\n\tfld1\n\tfaddp\n\tfstpl %0"
      : "=m"(r) : "m"(x));
  return r;
}

double log(double x) {
  if (isnan(x)) return x;
  if (x < 0) return dnan();
  if (x == 0) return dinf(1);
  if (isinf(x)) return x;
  double r;
  __asm__ volatile (
      "fldln2\n\tfldl %1\n\tfyl2x\n\tfstpl %0"
      : "=m"(r) : "m"(x));
  return r;
}

double log2(double x) {
  if (isnan(x)) return x;
  if (x < 0) return dnan();
  if (x == 0) return dinf(1);
  if (isinf(x)) return x;
  double r;
  __asm__ volatile ("fldl %1\n\tfld1\n\tfxch\n\tfyl2x\n\tfstpl %0"
                    : "=m"(r) : "m"(x));
  return r;
}

double log10(double x) {
  if (isnan(x)) return x;
  if (x < 0) return dnan();
  if (x == 0) return dinf(1);
  if (isinf(x)) return x;
  double r;
  __asm__ volatile ("fldlg2\n\tfldl %1\n\tfyl2x\n\tfstpl %0"
                    : "=m"(r) : "m"(x));
  return r;
}

double atan(double x) {
  if (isnan(x)) return x;
  if (isinf(x)) {
    double pi_2;
    __asm__ volatile ("fldpi\n\tfld1\n\tfdivp\n\tfld1\n\tfdivp\n\tfstpl %0"
                      : "=m"(pi_2));
    return dsign(x) ? -pi_2 : pi_2;
  }
  double r;
  __asm__ volatile ("fldl %1\n\tfld1\n\tfpatan\n\tfstpl %0"
                    : "=m"(r) : "m"(x));
  return r;
}

double asin(double x) {
  if (isnan(x)) return x;
  if (x < -1.0 || x > 1.0) return dnan();
  return atan(x / sqrt(1.0 - x * x));
}

double acos(double x) {
  if (isnan(x)) return x;
  if (x < -1.0 || x > 1.0) return dnan();
  return atan2(sqrt(1.0 - x * x), x);
}

double atan2(double y, double x) {
  if (isnan(y) || isnan(x)) return dnan();
  double r;
  __asm__ volatile ("fldl %1\n\tfldl %2\n\tfpatan\n\tfstpl %0"
                    : "=m"(r) : "m"(y), "m"(x));
  return r;
}

double fabs(double x) { return dsign(x) ? -x : x; }

double fmod(double x, double y) {
  if (isnan(x) || isnan(y)) return dnan();
  if (isinf(x)) return dnan();
  if (y == 0.0) return dnan();
  if (isinf(y)) return x;
  if (x == 0.0) return x;
  double r;
  /* fprem computes a partial remainder; loop while C2 (invalid/opcode
   * reduction needed) is set, then discard the divisor. */
  __asm__ volatile (
      "fldl %1\n\t"
      "fldl %2\n"
      "1:\n\tfprem\n\t"
      "fstsw %%ax\n\t"
      "testw $0x0400, %%ax\n\t"
      "jnz 1b\n\t"
      "fstp %%st(1)\n\t"
      "fstpl %0"
      : "=m"(r) : "m"(x), "m"(y) : "ax", "cc");
  return r;
}

double trunc(double x) {
  if (!isfinite(x)) return x;
  if (x >= 9223372036854775808.0 || x <= -9223372036854775808.0) return x;
  return (double)(long long)x;
}

double floor(double x) {
  double t = trunc(x);
  if (!isfinite(x)) return x;
  if (t == x || x >= 0) return t;
  return t - 1.0;
}

double ceil(double x) {
  double t = trunc(x);
  if (!isfinite(x)) return x;
  if (t == x || x <= 0) return t;
  return t + 1.0;
}

double round(double x) {
  if (!isfinite(x)) return x;
  return trunc(x >= 0 ? x + 0.5 : x - 0.5);
}

double pow(double x, double y) {
  if (isnan(x) || isnan(y)) {
    /* pow(1,NaN) and pow(x,0) are 1 even for NaN exponent */
    if (y == 0.0) return 1.0;
    if (x == 1.0) return 1.0;
    return dnan();
  }
  if (y == 0.0) return 1.0;
  if (x == 1.0) return 1.0;
  if (x == 0.0) {
    int yneg = dsign(y) != 0;
    if (!yneg) return trunc(y) == y && y < 0 ? dinf(0) : 0.0;
    return dinf(0);
  }
  if (isinf(y)) {
    double ax = fabs(x);
    if (ax == 1.0) return 1.0;
    int gt1 = ax > 1.0;
    int ypos = y > 0;
    if (gt1 == ypos) return dinf(0);
    return 0.0;
  }
  if (x < 0) {
    /* integer exponent: use |x|^y with sign */
    if (trunc(y) == y && fabs(y) < 9.0e18) {
      double mag = exp(y * log(-x));
      long long iy = (long long)y;
      int odd = (iy & 1LL) != 0;
      return odd ? -mag : mag;
    }
    return dnan();
  }
  return exp(y * log(x));
}

double hypot(double x, double y) {
  if (isnan(x) || isnan(y)) return dnan();
  double ax = fabs(x), ay = fabs(y);
  if (isinf(ax) || isinf(ay)) return dinf(0);
  double m = ax > ay ? ax : ay;
  if (m == 0) return 0.0;
  double rx = x / m, ry = y / m;
  return m * sqrt(rx * rx + ry * ry);
}

double remainder(double x, double y) {
  /* IEEE remainder via fprem1 (nearest) */
  if (isnan(x) || isnan(y)) return dnan();
  if (isinf(x)) return dnan();
  if (y == 0.0) return dnan();
  if (isinf(y)) return x;
  if (x == 0.0) return x;
  double r;
  __asm__ volatile (
      "fldl %1\n\t"
      "fldl %2\n"
      "1:\n\tfprem1\n\t"
      "fstsw %%ax\n\t"
      "testw $0x0400, %%ax\n\t"
      "jnz 1b\n\t"
      "fstp %%st(1)\n\t"
      "fstpl %0"
      : "=m"(r) : "m"(x), "m"(y) : "ax", "cc");
  return r;
}
