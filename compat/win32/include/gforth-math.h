/* Math functions for the Windows build.

   The engine calls the C library by its usual names (see prim).  These
   macros send the calls to the glibc functions in compat/win32/glibc-math, so
   that the results are the same as those of Gforth on Linux.  math.h must be
   read first, so that its declarations are not renamed. */

#ifndef GFORTH_MATH_H
#define GFORTH_MATH_H

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <math.h>

double gf_sin(double);
double gf_cos(double);
double gf_tan(double);
double gf_exp(double);
double gf_expm1(double);
double gf_log1p(double);
double gf_atan(double);
double gf_asin(double);
double gf_acos(double);
double gf_sinh(double);
double gf_tanh(double);
double gf_atanh(double);
double gf_log(double);
double gf_log10(double);
double gf_pow(double, double);
double gf_atan2(double, double);
void gf_sincos(double, double *, double *);
double __exp10(double);
double __ieee754_cosh(double);
double __asinh(double);
double __ieee754_acosh(double);

#define sin gf_sin
#define cos gf_cos
#define tan gf_tan
#define exp gf_exp
#define expm1 gf_expm1
#define log1p gf_log1p
#define atan gf_atan
#define asin gf_asin
#define acos gf_acos
#define sinh gf_sinh
#define tanh gf_tanh
#define atanh gf_atanh
#define log gf_log
#define log10 gf_log10
#define pow gf_pow
#define atan2 gf_atan2
#define sincos gf_sincos
#define exp10 __exp10
#define cosh __ieee754_cosh
#define asinh __asinh
#define acosh __ieee754_acosh

#endif
