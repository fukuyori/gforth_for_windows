"""Run Gforth in a Windows pseudo console: send keys, resize it, read its screen.

Used by the check-*.py scripts in this directory.  They take the arguments
[--conpty conpty.dll] [gforth.exe [gforth-advanced.fi]].

This file is part of Gforth and in the public domain.
"""
import ctypes as C
import json, os, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from ctypes import wintypes as W

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
k = C.WinDLL("kernel32", use_last_error=True)
pty = k
if sys.argv[1:2] == ["--conpty"]:
    pty = C.WinDLL(os.path.abspath(sys.argv[2]))
    del sys.argv[1:3]


class COORD(C.Structure):
    _fields_ = [("X", C.c_short), ("Y", C.c_short)]


class SCREEN(C.Structure):
    _fields_ = [("size", COORD), ("cursor", COORD), ("attr", W.WORD), ("window", C.c_short * 4), ("max", COORD)]


class STARTUPINFO(C.Structure):
    _fields_ = [("cb", W.DWORD), ("r", W.LPWSTR), ("desktop", W.LPWSTR), ("title", W.LPWSTR)] + \
        [(n, W.DWORD) for n in ("x", "y", "xs", "ys", "xc", "yc", "fill", "flags")] + \
        [("show", W.WORD), ("cb2", W.WORD), ("r2", C.c_void_p), ("i", W.HANDLE), ("o", W.HANDLE), ("e", W.HANDLE),
         ("attributes", C.c_void_p)]


class PROCESS(C.Structure):
    _fields_ = [("process", W.HANDLE), ("thread", W.HANDLE), ("pid", W.DWORD), ("tid", W.DWORD)]


pty.CreatePseudoConsole.argtypes = [COORD, W.HANDLE, W.HANDLE, W.DWORD, C.POINTER(W.HANDLE)]
pty.CreatePseudoConsole.restype = C.c_long
pty.ResizePseudoConsole.argtypes = [W.HANDLE, COORD]
k.InitializeProcThreadAttributeList.argtypes = [C.c_void_p, W.DWORD, W.DWORD, C.POINTER(C.c_size_t)]
k.UpdateProcThreadAttribute.argtypes = [C.c_void_p, W.DWORD, C.c_size_t, C.c_void_p, C.c_size_t, C.c_void_p, C.c_void_p]
k.TerminateProcess.argtypes = [W.HANDLE, W.UINT]
k.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p, W.DWORD, W.DWORD, W.HANDLE]
k.CreateFileW.restype = W.HANDLE
k.GetConsoleScreenBufferInfo.argtypes = [W.HANDLE, C.POINTER(SCREEN)]
k.ReadConsoleOutputCharacterW.argtypes = [W.HANDLE, W.LPWSTR, W.DWORD, COORD, C.POINTER(W.DWORD)]


def watch(pid):
    """Helper process: attach to the console of PID and report its screen for each input line."""
    k.FreeConsole()
    if not k.AttachConsole(pid):
        raise C.WinError(C.get_last_error())
    k.SetConsoleCtrlHandler(None, True)
    h = k.CreateFileW("CONOUT$", 0xC0000000, 3, None, 3, 0, None)
    for _ in sys.stdin:
        s, n, lines = SCREEN(), W.DWORD(), []
        k.GetConsoleScreenBufferInfo(h, C.byref(s))
        for y in range(s.size.Y):
            t = C.create_unicode_buffer(s.size.X + 1)
            k.ReadConsoleOutputCharacterW(h, t, s.size.X, COORD(0, y), C.byref(n))
            lines.append(t.value.rstrip())
        print(json.dumps([s.cursor.X, s.cursor.Y, lines]), flush=True)


class Session:
    def __init__(self, command, cols=100, rows=30):
        def pipe():
            r, w = W.HANDLE(), W.HANDLE()
            assert k.CreatePipe(C.byref(r), C.byref(w), None, 0)
            return r, w
        in_read, self.input = pipe()
        self.output, out_write = pipe()
        self.console = W.HANDLE()
        assert pty.CreatePseudoConsole(COORD(cols, rows), in_read, out_write, 0, C.byref(self.console)) == 0
        n = C.c_size_t()
        k.InitializeProcThreadAttributeList(None, 1, 0, C.byref(n))
        self.attributes = C.create_string_buffer(n.value)
        assert k.InitializeProcThreadAttributeList(self.attributes, 1, 0, C.byref(n))
        assert k.UpdateProcThreadAttribute(self.attributes, 0, 0x20016, self.console, C.sizeof(W.HANDLE), None, None)
        start, self.child = STARTUPINFO(), PROCESS()
        start.cb, start.flags = C.sizeof(STARTUPINFO), 0x100
        start.attributes = C.cast(self.attributes, C.c_void_p)
        self.dir = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        env = {**os.environ, "GFORTHHIST": self.dir.name.replace("\\", "/") + "/history", "TERM": "xterm-256color",
               "GFORTH_WIN_STATUS": "1"}
        block = C.create_unicode_buffer("\0".join(f"{a}={b}" for a, b in env.items()) + "\0\0")
        if not k.CreateProcessW(None, C.create_unicode_buffer(command), None, None, False, 0x80400, block, ROOT,
                                C.byref(start), C.byref(self.child)):
            raise C.WinError(C.get_last_error())
        threading.Thread(target=self.drain, daemon=True).start()
        time.sleep(1.5)
        self.watcher = subprocess.Popen([sys.executable, __file__, "--watch", str(self.child.pid)],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def drain(self):
        b, n = C.create_string_buffer(65536), W.DWORD()
        while k.ReadFile(self.output, b, 65536, C.byref(n), None) and n.value:
            if b"\x1b[c" in b.raw[:n.value]:	# the newer pseudo console waits for the answer
                self.send("\x1b[?61;22c", 0)

    def send(self, text, wait=0.4):
        b, n = text.encode(), W.DWORD()
        k.WriteFile(self.input, b, len(b), C.byref(n), None)
        time.sleep(wait)

    def resize(self, cols, rows, wait=0.25):
        pty.ResizePseudoConsole(self.console, COORD(cols, rows))
        time.sleep(wait)

    def screen(self):
        self.watcher.stdin.write("\n")
        self.watcher.stdin.flush()
        return json.loads(self.watcher.stdout.readline())

    def close(self):
        # ends the Gforth of this session, also when it runs below cmd.exe
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(self.child.pid)], capture_output=True)
        self.watcher.kill()
        self.watcher.wait()
        self.dir.cleanup()


def main(make_checks):
    """MAKE_CHECKS gets the command that starts Gforth and returns a list of (name, command, function)."""
    native = os.path.join(ROOT, "build", "native")
    args = [os.path.abspath(a) for a in sys.argv[1:]]
    exe = args[0] if args else os.path.join(native, "gforth.exe")
    image = args[1] if len(args) > 1 else os.path.join(native, "gforth-advanced.fi")
    checks = make_checks(f'"{exe}" -i "{image}"')

    def run(check):
        name, cmd, function = check
        s = Session(cmd)
        try:
            ok, detail = function(s)
            if not ok:
                detail += "\n" + "\n".join("       |" + l for l in s.screen()[2] if l)
        except Exception as e:
            ok, detail = False, repr(e)
        finally:
            s.close()
        return ok, f"{'PASS' if ok else 'FAIL'}   {name:24} {detail}"

    with ThreadPoolExecutor(4) as pool:
        results = list(pool.map(run, checks))
    sys.stdout.reconfigure(encoding="utf8", errors="replace")
    print("\n".join(text for _, text in results))
    return 0 if all(ok for ok, _ in results) else 1


if __name__ == "__main__" and sys.argv[1:2] == ["--watch"]:
    watch(int(sys.argv[2]))
