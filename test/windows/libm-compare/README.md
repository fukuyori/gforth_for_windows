# Comparison with the libm in WSL

These programs check that the math functions of the Windows build
(`compat/win32/glibc-math`) give the same results as glibc.  They need Python,
clang, and a WSL distribution on x86-64 with gcc and glibc 2.43 (other versions
of glibc may give other results).  Run them after a change of the clang version,
the compiler options, or the sources of the math functions.

- `python test/windows/libm-compare/compare.py [seconds]` compiles the functions
  with clang for Linux, links them with the libm in WSL and compares random
  values for the given time (default: 25 s for each of the FMA and the baseline
  version).  It prints the number of differences for each function; the exit
  code is 0 if there are none.  Outputs are in `build/libm-compare`.
- `python test/windows/libm-compare/make-math-test.py` writes
  `test/windows/math.fs` again.  It also needs `gforth-itc` in WSL.

`compare.py` checks clang's code for Linux, not the Windows object files; those
are checked by `math.fs` (`test/windows/run-tests.ps1`).
