/* Freestanding <math.h> subset ("klibk").
 *
 * The i386 kernel uses the x87 FPU (present on every CPU QEMU/GRUB
 * boots, and the 32-bit baseline for double math).  Implementations
 * in math.c are short inline-asm wrappers around x87 instructions
 * (fsqrt, fsin, fpatan, fyl2x, fprem, ...) plus a few C edge cases.
 * Domain handling follows the vendored POORIA natives, which check
 * domains before calling (e.g. log) and raise POORIA faults.
 */
#ifndef KLIBK_MATH_H
#define KLIBK_MATH_H

#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)

#define NAN (__builtin_nan(""))
#define INFINITY (__builtin_inf())

double sqrt(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double exp(double x);
double log(double x);
double log2(double x);
double log10(double x);
double pow(double x, double y);
double fabs(double x);
double fmod(double x, double y);
double floor(double x);
double ceil(double x);
double trunc(double x);
double round(double x);
double hypot(double x, double y);
double remainder(double x, double y);

#endif
