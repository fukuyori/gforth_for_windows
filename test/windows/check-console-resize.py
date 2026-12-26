"""Check key input and the position of the input line while the window is resized.

Usage: python check-console-resize.py [--conpty conpty.dll] [gforth.exe [gforth-advanced.fi]]

Runs Gforth in pseudo consoles, resizes them, and reads their screens.  The
exit code is 0 if all checks pass.  Terminals such as Windows Terminal and
WezTerm come with a newer pseudo console than Windows; --conpty uses it.  A pseudo console wraps lines like a
terminal, but Windows Terminal and WezTerm also keep a screen of their own, so
this does not replace a look at the real terminals.

This file is part of Gforth and in the public domain.
"""
import sys, time

sys.dont_write_bytecode = True
import pseudo_console

WIDTH = [(c, 30) for c in range(97, 70, -3)] + [(c, 30) for c in range(73, 101, 3)]
HEIGHT = [(100, r) for r in range(29, 20, -1)] + [(100, r) for r in range(22, 31)]
BOTH = [(100 - 3 * i, 30 - i) for i in range(1, 11)] + [(70 + 3 * i, 20 + i) for i in range(1, 11)]
FAST = list(range(99, 59, -1)) + list(range(60, 101))
KEYS = "abcdefghijklmnopqrstuvwxyz0123456789"


def no_lost_keys(s):
    for i in range(12):
        s.resize(99 - i, 30 - i % 3)
    for c in KEYS:
        s.send(c, 0.03)
    time.sleep(0.4)
    return KEYS in "\n".join(s.screen()[2]), "all keys after 12 resizes arrive"


def input_line(changes, lines_above, lowest):
    def check(s):
        s.send("\r" * lines_above, 0.8)
        s.send("1 2 3")
        rows = [s.screen()[1]]
        for size in changes:
            s.resize(*size)
            rows.append(s.screen()[1])
        time.sleep(0.7)				# the bar is drawn when the size is stable
        _, y, lines = s.screen()
        bars = sum("o:Forth" in l for l in lines)
        ok = min(rows) >= min(rows[0], lowest) and lines[y] == "1 2 3" and bars == 1
        s.send(" + + .\r")
        return ok and "1 2 3 + + . 6  ok" in "\n".join(s.screen()[2]), f"cursor lines {rows}, {bars} bar(s)"
    return check


def text_stays(changes):
    """Resize as fast as with the mouse; the lines above the input must stay."""
    def check(s):
        s.send(": t 40 0 do cr i . loop ; t\r", 0.8)
        s.send("1 2 3")
        for size in changes:
            s.resize(*size, 0.016)
        time.sleep(0.7)
        lines = s.screen()[2]
        height = min(r for _, r in changes)
        want = [str(i) for i in range(39 - (height - 4), 39)]
        kept = [l.split()[0] for l in lines if l.split() and l.split()[0] in want]
        return kept == want, f"{len(kept)} of {len(want)} lines above the input are left"
    return check


def start_screen(pause):
    """Most of the screen is empty: all the text stays, also when its lines are wrapped."""
    def check(s):
        before = [l for l in s.screen()[2] if l and "o:Forth" not in l]
        for i in list(range(5, 55, 5)) + list(range(45, -1, -5)):
            s.resize(100 - i, 30 - i // 5, pause)
        time.sleep(0.7)
        _, y, lines = s.screen()
        after = [l for l in lines if l and "o:Forth" not in l]
        bars = [i for i, l in enumerate(lines) if "o:Forth" in l]
        return after == before and bars == [len(lines) - 1], f"{len(after)} of {len(before)} lines are left, bar in {bars}"
    return check


def cursor_inside(s):
    """The cursor is in the first line of an input that takes two lines after the resize."""
    text = "1 " + " 1 +" * 14 + " ."
    s.send("\r" * 3)
    s.send(text)
    s.send("\x1b[H")
    s.resize(50, 30, 0.8)
    x, y, lines = s.screen()
    ok = (lines[y] + lines[y + 1]).replace(" ", "") == text.replace(" ", "") and "o:Forth" in lines[-1] and x == 0
    s.send("7 drop ")
    s.send("\r")
    return ok and "15  ok" in "\n".join(s.screen()[2]), f"cursor ({x},{y}), then edited"


def wrapped_line(s):
    """The line fits before the resize and takes two lines after it."""
    text = "1 " + " 1 +" * 14 + " ."		# 60 characters
    s.send("\r" * 30, 0.8)
    s.send(text)
    s.resize(50, 30)
    s.send("\x1b[D")				# left: redraws the line
    shown = "".join(l.ljust(50) for l in s.screen()[2])
    s.send("\r")
    return shown.count("1  1 +") == 1 and text in shown and "15  ok" in "\n".join(s.screen()[2]), \
        "the line is wrapped by the resize, then edited"


def utf8_keys(s):
    s.send(": t 24 0 do key . loop ; t\r")
    s.resize(95, 30)
    s.send("あ字😀é", 0.3)
    s.resize(90, 30)
    s.send("z" * 12)
    want = " ".join(str(b) for b in ("あ字😀é" + "z" * 12).encode())
    return want in " ".join("".join(l.ljust(90) for l in s.screen()[2]).split()), "UTF-8 bytes of multi-byte keys"


def checks(command):
    return [
        ("keys", command, no_lost_keys),
        ("width", command, input_line(WIDTH, 30, 28)),
        ("height", command, input_line(HEIGHT, 30, 19)),
        ("both", command, input_line(BOTH, 30, 18)),
        ("start screen", command, start_screen(0.03)),
        ("start screen, slow", command, start_screen(0.4)),
        ("cursor inside", command, cursor_inside),
        ("text, width", command, text_stays([(c, 30) for c in FAST])),
        ("text, both", command, text_stays([(c, 30 - min(i, 80 - i) // 4) for i, c in enumerate(FAST)])),
        ("wrapped line", command, wrapped_line),
        ("utf-8 keys", f'cmd /c "chcp 65001 >nul & {command}"', utf8_keys),
    ]


if __name__ == "__main__":
    sys.exit(pseudo_console.main(checks))
