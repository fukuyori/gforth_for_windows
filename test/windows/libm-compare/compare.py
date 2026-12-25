"""Compare compat/win32/glibc-math with the libm in WSL.

Usage: python compare.py [seconds per version, default 25]

This file is part of Gforth and in the public domain.
"""
import os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../../.."))
os.chdir(ROOT)
SECONDS = sys.argv[1] if len(sys.argv) > 1 else "25"
CLANG = os.environ.get("CLANG", "C:/Program Files/LLVM/bin/clang.exe")
SRC = "compat/win32/glibc-math"
OUT = "build/libm-compare"
HERE = "test/windows/libm-compare"
os.makedirs(OUT, exist_ok=True)


def wsl(*args):
    return subprocess.run(["wsl", "-e", *args], capture_output=True, encoding="utf8", check=True).stdout.strip()


# The file lists are those of the Windows build.
build = open("scripts/build-native.ps1", encoding="utf8").read()
lists = re.findall(r"foreach \(\$name in @\(([^)]*)\)\)", build[build.index("$mathRoot ="):])
two_versions, one_version = ([n for n in re.findall(r'"(\w+)"', x)] for x in lists[:2])

# Selection by a variable that mass.c sets instead of by CPUID.
d = open(SRC + "/dispatch.c").read().replace("#include <intrin.h>\n", "")
d, n = re.subn(r"__attribute__\(\(constructor.*?\n}\n", "", d, flags=re.S)
assert n == 1 and "static int use_fma;" in d
open(OUT + "/dispatch.c", "w").write(d.replace("static int use_fma;", "int use_fma;"))

inc = "//wsl.localhost/" + wsl("sh", "-c", "echo $WSL_DISTRO_NAME") + "/usr/include"
shim = ["-I" + SRC + "/shim", "-I" + SRC, "-include", SRC + "/shim/shim.h"]
fma = ["-DGF_SUFFIX=_fma", "-mfma", "-mavx2", "-ffp-contract=fast", "-D__FP_FAST_FMA=1"]
base = ["-DGF_SUFFIX=_base", "-ffp-contract=off"]
jobs = [(f"{SRC}/{f}.c", f + "-fma", shim + fma) for f in two_versions]
jobs += [(f"{SRC}/{f}.c", f + "-base", shim + base) for f in two_versions]
jobs += [(f"{SRC}/{f}.c", f, shim + ["-ffp-contract=off"]) for f in one_version]
jobs += [(OUT + "/dispatch.c", "dispatch", [])]


def compile(job):
    src, name, flags = job
    subprocess.run([CLANG, "-target", "x86_64-unknown-linux-gnu", "-D_GNU_SOURCE", "-O2", "-w", "-fPIC",
                    "-fno-math-errno", *flags, "-isystem", inc, "-isystem", inc + "/x86_64-linux-gnu",
                    "-c", src, "-o", f"{OUT}/{name}.o"], check=True)
    return f"{OUT}/{name}.o"


with ThreadPoolExecutor(8) as pool:
    objects = list(pool.map(compile, jobs))
subprocess.run(["wsl", "--cd", ROOT, "-e", "gcc", "-O2", "-w", "-fno-builtin", HERE + "/mass.c", *objects,
                "-o", OUT + "/mass", "-lm", "-lpthread"], check=True)
status = 0
for version, env in (("fma", []), ("base", ["env", "GLIBC_TUNABLES=glibc.cpu.hwcaps=-FMA,-AVX2,-FMA4"])):
    print(f"== {version} version", flush=True)
    status |= subprocess.run(["wsl", "--cd", ROOT, "-e", *env, OUT + "/mass", SECONDS, version]).returncode
sys.exit(status)
