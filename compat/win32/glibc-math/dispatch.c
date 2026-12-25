/* Run-time selection between the FMA and the baseline versions, as in glibc
   (sysdeps/x86_64/fpu/multiarch).  The results of the two differ in the last
   bit for some arguments, so the same condition as in glibc is used.

   This file is part of Gforth and in the public domain. */

#include <intrin.h>
#include <math.h>

static int use_fma;

__attribute__((constructor, target("xsave"))) static void select_version(void)
{
  int r[4], max;
  __cpuid(r, 0);
  max = r[0];
  __cpuid(r, 1);
  if (max >= 7 && (r[2] & (1 << 12)) && (r[2] & (1 << 27)) /* FMA, OSXSAVE */
      && (_xgetbv(0) & 6) == 6) {			   /* OS saves YMM */
    __cpuidex(r, 7, 0);
    use_fma = (r[1] >> 5) & 1;	/* AVX2 */
  }
}

#define VERSIONS1(n) double n##_fma(double); double n##_base(double)
#define SELECT1(n) VERSIONS1(n); \
  double n(double x) { return use_fma ? n##_fma(x) : n##_base(x); }
/* glibc's binary returns a NaN with a positive sign for invalid arguments */
#define SELECT1_NAN(n) VERSIONS1(n); \
  double n(double x) { \
    double r = use_fma ? n##_fma(x) : n##_base(x); \
    return __builtin_expect(r != r, 0) && x == x ? __builtin_nan("") : r; }
#define SELECT2(n) double n##_fma(double, double); double n##_base(double, double); \
  double n(double x, double y) { return use_fma ? n##_fma(x, y) : n##_base(x, y); }

SELECT1(gf_sin)
SELECT1(gf_cos)
SELECT1(gf_tan)
SELECT1(gf_exp)
SELECT1(gf_expm1)
SELECT1(gf_log1p)
SELECT1(gf_atan)
SELECT1_NAN(gf_asin)
SELECT1_NAN(gf_acos)
SELECT1(gf_sinh)
SELECT1(gf_tanh)
SELECT1(gf_atanh)
SELECT1(gf_log)
SELECT2(gf_pow)
SELECT2(gf_atan2)

void gf_sincos_fma(double, double *, double *);
void gf_sincos_base(double, double *, double *);
void gf_sincos(double x, double *s, double *c)
{
  if (use_fma)
    gf_sincos_fma(x, s, c);
  else
    gf_sincos_base(x, s, c);
}

double __ieee754_log10(double);
double gf_log10(double x)
{
  double r = __ieee754_log10(x);
  return __builtin_expect(r != r, 0) && x == x ? __builtin_nan("") : r;
}
