/* Stand-in for glibc's internal headers, so that the math sources of
   glibc compile with clang for Windows.  The header files next to this one
   only include it.  Rounding modes other than round-to-nearest and spurious
   floating-point exceptions are not taken care of.

   This file is part of Gforth and in the public domain. */
#ifndef SHIM_H
#define SHIM_H
#define _USE_MATH_DEFINES
#include <math.h>
#include <float.h>
#include <errno.h>
#include <fenv.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define __glibc_likely(c) __builtin_expect(!!(c),1)
#define __glibc_unlikely(c) __builtin_expect(!!(c),0)
#define attribute_hidden
#define __always_inline inline __attribute__((always_inline))
#define __set_errno(e) (errno=(e))
#define libm_alias_double(a,b)
#define libm_alias_finite(a,b)
#define libc_ifunc_redirected(a,b,c)
#define strong_alias(a,b)
#define weak_alias(a,b)
#define hidden_def(a)
#define libm_hidden_def(a)
#define libm_hidden_proto(a)
#define versioned_symbol(a,b,c,d) extern int shim_dummy
#define libm_alias_double_no_compat(a,b)
#define SHLIB_COMPAT(a,b,c) 0
#define LIBM_SVID_COMPAT 0
#define SET_RESTORE_ROUND(m) ((void)0)
#define SET_RESTORE_ROUND_53BIT(m) ((void)0)
#define SET_RESTORE_ROUND_NOEX(m) ((void)0)
#define math_narrow_eval(x) (x)
#define math_opt_barrier(x) (x)
#define math_force_eval(x) ((void)(x))
#define math_check_force_underflow(x) ((void)0)
#define math_check_force_underflow_nonneg(x) ((void)0)
#define array_length(a) (sizeof(a)/sizeof((a)[0]))
#define HIGH_ORDER_BIT_IS_SET_FOR_SNAN 0
#define FIX_INT_FP_CONVERT_ZERO 0
#define DIAG_PUSH_NEEDS_COMMENT
#define DIAG_POP_NEEDS_COMMENT
#define DIAG_IGNORE_NEEDS_COMMENT(a,b)
#define DIAG_IGNORE_Os_NEEDS_COMMENT(a,b)
#define stdc_leading_zeros(x) __builtin_clzll(x)
#ifndef __BYTE_ORDER
#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN 4321
#define __BYTE_ORDER __LITTLE_ENDIAN
#define BYTE_ORDER __BYTE_ORDER
#define LITTLE_ENDIAN __LITTLE_ENDIAN
#define BIG_ENDIAN __BIG_ENDIAN
#define __FLOAT_WORD_ORDER __BYTE_ORDER
#endif
typedef union{double value;struct{uint32_t lsw,msw;}parts;uint64_t word;}ieee_double_shape_type;
#define EXTRACT_WORDS(h,l,d) do{ieee_double_shape_type u_;u_.value=(d);(h)=u_.parts.msw;(l)=u_.parts.lsw;}while(0)
#define EXTRACT_WORDS64(i,d) do{ieee_double_shape_type u_;u_.value=(d);(i)=u_.word;}while(0)
#define INSERT_WORDS64(d,i) do{ieee_double_shape_type u_;u_.word=(i);(d)=u_.value;}while(0)
#define INSERT_WORDS(d,h,l) do{ieee_double_shape_type u_;u_.parts.msw=(h);u_.parts.lsw=(l);(d)=u_.value;}while(0)
#define GET_HIGH_WORD(i,d) do{ieee_double_shape_type u_;u_.value=(d);(i)=u_.parts.msw;}while(0)
#define GET_LOW_WORD(i,d) do{ieee_double_shape_type u_;u_.value=(d);(i)=u_.parts.lsw;}while(0)
#define SET_HIGH_WORD(d,v) do{ieee_double_shape_type u_;u_.value=(d);u_.parts.msw=(v);(d)=u_.value;}while(0)
#define SET_LOW_WORD(d,v) do{ieee_double_shape_type u_;u_.value=(d);u_.parts.lsw=(v);(d)=u_.value;}while(0)
#define DIAG_IGNORE_Os_NEEDS_COMMENT_GCC(a,b)
/* Keep the compiler from fusing the multiplication that produced x with a
   following addition.  Used where clang fuses, but GCC (and thus the binary of
   glibc) does not, which changes the last bit of some results. */
#define GF_NO_FUSE(x) __asm__ ("" : "+x" (x))
#define NOINLINE __attribute__((noinline))
#define LITTLE_ENDI 1
#define HIGH_HALF 1
#define LOW_HALF 0
static inline double shim_roundeven(double x){return __builtin_roundeven(x);}
#define roundeven shim_roundeven
#define __copysign copysign
#define __fabs fabs
#define __isnan isnan
#define __floor floor
#define __fma __builtin_fma
/* glibc selects an FMA or a baseline version of these functions at run time.
   GF_SUFFIX names the version being compiled.  Files without it have only a
   baseline version and call the dispatching functions of dispatch.c. */
#ifdef GF_SUFFIX
#define GF_CAT2(a,b) a##b
#define GF_CAT(a,b) GF_CAT2(a,b)
#define GF_NAME(n) GF_CAT(n,GF_SUFFIX)
#define __ieee754_asin GF_NAME(gf_asin)
#define __ieee754_acos GF_NAME(gf_acos)
#define __ieee754_atan2 GF_NAME(gf_atan2)
#define __ieee754_atanh GF_NAME(gf_atanh)
#define __ieee754_sinh GF_NAME(gf_sinh)
#define __exp GF_NAME(gf_exp)
#define __log GF_NAME(gf_log)
#define __pow GF_NAME(gf_pow)
#define __atan GF_NAME(gf_atan)
#define __expm1 GF_NAME(gf_expm1)
#define __log1p GF_NAME(gf_log1p)
#define __sin GF_NAME(gf_sin)
#define __cos GF_NAME(gf_cos)
#define __sincos GF_NAME(gf_sincos)
#define __tan GF_NAME(gf_tan)
#define __tanh GF_NAME(gf_tanh)
#else
#define __exp gf_exp
#define __log gf_log
#define __expm1 gf_expm1
#endif
#define __ieee754_exp __exp
#define __ieee754_log __log
double __exp(double);
double __log(double);
double __expm1(double);
int __branred(double,double*,double*);
#endif
