/* Correctly rounded math functions for the Windows build.

   The engine calls the C library by its usual names (see prim).  These
   macros send the calls to the CORE-MATH functions in compat/win32/math.
   math.h must be read first, so that its declarations are not renamed. */

#ifndef GFORTH_MATH_H
#define GFORTH_MATH_H

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <math.h>

double cr_expm1(double);
double cr_log1p(double);
double cr_exp10(double);

#define expm1 cr_expm1
#define log1p cr_log1p
#define exp10 cr_exp10

#endif
