# Math functions from glibc

The Windows build uses these functions instead of those of the Microsoft C
runtime, so that the math words give the same results, bit for bit, as Gforth
on Linux (x86-64).  `../include/gforth-math.h` redirects the engine's calls.

- Source: GNU C Library 2.43, `sysdeps/ieee754/dbl-64/`
  (https://sourceware.org/glibc/), taken from the tag `glibc-2.43`, commit
  `f762ccf84f122d1354f103a151cba8bde797d521`
- Words: `FSIN` `FCOS` `FTAN` `FSINCOS` `FASIN` `FACOS` `FATAN` `FATAN2`
  `FSINH` `FCOSH` `FTANH` `FASINH` `FACOSH` `FATANH` `FEXP` `FEXPM1` `FALOG`
  `FLN` `FLNP1` `FLOG` `F**`

## Licenses

Each file carries its own notice, which must be kept:

- GNU LGPL 2.1 or later (`COPYING.LIB`): most files
- MIT, from CORE-MATH: `e_acosh.c` `e_atanh.c` `s_asinh.c` `ddcoremath.h`
  `s_asincosh_data.*` `s_atanh_data.*`
- Sun Microsystems' notice: `e_cosh.c` `e_log10.c` `e_sinh.c` `s_expm1.c`
  `s_log1p.c` `s_tanh.c`

`dispatch.c` and `shim/` are not from glibc.  `shim/shim.h` stands in for
glibc's internal headers.

## How the results are kept equal

On CPUs with FMA and AVX2, glibc uses versions of some functions in which GCC
has contracted multiplications and additions to FMA instructions; on other CPUs
it uses versions without them.  The two differ in the last bit for a few
arguments.  `build-native.ps1` compiles both versions, and `dispatch.c` selects
with the same condition as glibc.

clang and GCC do not contract in exactly the same places.  Where this changes
results, `GF_NO_FUSE` keeps clang from contracting.  These are the only changes
to the files from glibc (2026-12-25):

- `s_log1p.c`: `s * (hfsq + R)`
- `e_asin.c` (`acos`, 0.96875 <= |x| < 1): `p*(y+cc)`
- `e_atan2.c`: `zz` in the three branches for small quotients next to pi/2 or pi

**Another version of clang may contract differently.**  After a change of
compiler or options, run `test/windows/run-tests.ps1`; `test/windows/math.fs` has
expected values from Linux, including arguments for the places above.  It has
only a few thousand values, so it does not detect every difference.  Then run
`test/windows/libm-compare/compare.py`, which compares hundreds of millions of
values with the libm in WSL.
