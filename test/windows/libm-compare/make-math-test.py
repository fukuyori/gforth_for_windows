"""Write test/windows/math.fs with the results of Gforth in WSL.

Usage: python make-math-test.py

This file is part of Gforth and in the public domain.
"""
import os, random, re, struct, subprocess

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../../.."))
os.chdir(ROOT)
OUT = "build/libm-compare"
os.makedirs(OUT, exist_ok=True)


def bits(v):
    if isinstance(v, str):
        v = float.fromhex(v) if "x" in v else float(v)
    return "$%016X" % struct.unpack("<Q", struct.pack("<d", v))


# word: range of the random arguments
one={"fsin":10,"fcos":10,"ftan":10,"fexp":10,"fexpm1":2,"flnp1":10,"falog":10,"fatan":10,"fasin":1,"facos":1,"fsinh":10,"fcosh":10,"ftanh":3,"fasinh":10,"facosh":20,"fatanh":1,"fln":100,"flog":100,"fsqrt":100}
sp=[0.0,-0.0,1.0,-1.0,2.0,3.0,float("inf"),-float("inf"),1e-310,1e-10,-1e-10,1e22,710.0,-745.2]
# Arguments for which clang and GCC contracted differently.
new=[("facos","0x1.f5a045bf31bb8p-1",0),("facos","0x1.fc34f6e21eebcp-1",0),("facos","0.9691859650842232",0),("facos","0.9728153912348134",0),("flnp1","1.8196048317394697",0),("flnp1","205215102.80642557",0),("fln","80.95440473431903",0),("flog","84.10734755398688",0),
("fatan2","0x1.74a1485c2a32ep+2","0x1.67f761c195064p-2"),("fatan2","-0x1.8cedff2f18bp-3","-0x1.aa3909d59072cp+1")]
r = random.Random(43)
rows = []
for w, m in one.items():
    for x in sp + [r.uniform(-m, m) * (1 if i % 3 else (1 if m <= 1 else 50)) for i in range(90)]:
        if w in ("fln", "flog", "fsqrt", "facosh") and -1e3 < x < 0 and x not in sp:
            x = -x
        rows.append((w, bits(x), ""))
for i in range(120):
    rows.append(("f**", bits(r.uniform(0, 20)), bits(r.uniform(-20, 20))))
    rows.append(("fatan2", bits(r.uniform(-10, 10)), bits(r.uniform(-10, 10))))
rows += [(w, bits(x), bits(y) if y else "") for w, x, y in new]

ask = ["fvariable t : b>f t ! t f@ ; : .b t f! t @ hex 0 <# 16 0 do # loop #> type decimal cr ;"]
ask += [f"{x} b>f {y + ' b>f ' if y else ''}{w} .b" for w, x, y in rows]
open(OUT + "/ask.fs", "w", newline="\n").write("\n".join(ask) + "\nbye\n")


def answers(*env):
    t = subprocess.run(["wsl", "--cd", ROOT, "-e", *env, "gforth-itc", OUT + "/ask.fs"], stdin=subprocess.DEVNULL,
                       capture_output=True, encoding="utf8", errors="replace").stdout
    t = [l.strip() for l in t.splitlines() if re.fullmatch(r"[0-9A-F]{16}\s*", l)]
    assert len(t) == len(rows), (len(t), len(rows))
    return t


fma = answers()
base = answers("env", "GLIBC_TUNABLES=glibc.cpu.hwcaps=-FMA,-AVX2,-FMA4")
HEAD = r"""\ The math words must give the same results as Gforth on Linux (GitHub issue #1).
\ The expected values come from Gforth 1.0.2 with glibc 2.43 on x86-64.  Each
\ line: input bits, result bits on CPUs with FMA and AVX2, result bits on other
\ CPUs (glibc selects between two versions), word.
\ This file is in the public domain. NO WARRANTY.

decimal
variable math-cases  0 math-cases !
variable math-errors 0 math-errors !
fvariable math-tmp
: bits>f ( u -- r ) math-tmp ! math-tmp f@ ;
: f>bits ( r -- u ) math-tmp f! math-tmp @ ;
: math-check ( u-fma u-base u-got xt -- )
    1 math-cases +!  { fma base got xt }
    got fma = got base = or ?exit
    1 math-errors +!
    xt >name name>string type ."  expected " fma hex. ." or " base hex. ." got " got hex. cr ;
: m1 ( u u-fma u-base xt -- ) >r rot bits>f r@ execute f>bits r> math-check ;
: m2 ( u1 u2 u-fma u-base xt -- )
    >r 2swap swap bits>f bits>f r@ execute f>bits r> math-check ;
: check-sincos ( -- )
    20000 0 do
        i s>f 0.0137e f* 137e f- math-tmp f! math-tmp f@ { f: r }
        1 math-cases +!
        r fsincos r fcos f>bits f>bits <> r fsin f>bits f>bits <> or if
            1 math-errors +!
        then
    loop ;
"""
out = [HEAD]
for (w, x, y), p, q in zip(rows, fma, base):
    out.append(f"{x} {y + ' ' if y else ''}${p} ${q} ' {w} {'m2' if y else 'm1'}")
out.append("check-sincos\nmath-cases @ . .( cases, ) math-errors @ . .( errors) cr\nmath-errors @ [if] 1 (bye) [then]")
open("test/windows/math.fs", "w", newline="\n").write("\n".join(out) + "\n")
print(len(rows), "values")
