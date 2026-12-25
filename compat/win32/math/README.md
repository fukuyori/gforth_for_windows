# CORE-MATH functions

Correctly rounded math functions used by the Windows build.
`../include/gforth-math.h` redirects the engine's calls to them.

- Source: https://gitlab.inria.fr/core-math/core-math (`src/binary64/<function>/`)
- Commit: `441f0ee772d5643ff21b223ebdaf320505302694` (2026-12-22)
- License: MIT, see `LICENSE-CORE-MATH.txt`
- Local changes: none

| File | Function | Forth word |
| --- | --- | --- |
| `expm1.c` | `cr_expm1` | `FEXPM1` |
| `log1p.c`, `dint.h` | `cr_log1p` | `FLNP1` |
| `exp10.c` | `cr_exp10` | `FALOG` |

`build-native.ps1` always compiles these files with `-O2`.  They need no FMA
instructions.  `test/windows/math-*.fs` checks the results
(`scripts/run-tests.ps1`).
