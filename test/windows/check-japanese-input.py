"""Check the line editor with Japanese text: display, cursor, and the bytes of the line.

Usage: python check-japanese-input.py [--conpty conpty.dll] [gforth.exe [gforth-advanced.fi]]

LANG, LC_ALL and LC_CTYPE are unset, so this checks the defaults on Windows.
The exit code is 0 if all checks pass.

This file is part of Gforth and in the public domain.
"""
import os, sys, time

sys.dont_write_bytecode = True
import pseudo_console

for name in ("LANG", "LC_ALL", "LC_CTYPE"):
    os.environ.pop(name, None)

BS, LEFT, RIGHT, HOME, UP = "\x7f", "\x1b[D", "\x1b[C", "\x1b[H", "\x1b[A"


def edit(*steps):
    """Each step is (keys, expected line, expected cursor column); then the line is entered."""
    def check(s):
        s.send(": d source bounds ?do i c@ . loop postpone \\ ; immediate\r", 0.6)
        for keys, line, column in steps:
            for key in keys:
                s.send(key, 0.12)
            time.sleep(0.2)
            x, y, lines = s.screen()
            shown = lines[y]
            if (shown, x) != (line, column):
                return False, f"{keys}: {shown!r}, column {x}; expected {line!r}, column {column}"
        s.send("\r", 0.6)
        want = " ".join(str(b) for b in steps[-1][1].encode())
        return want in " ".join("".join(s.screen()[2]).split()), "line on the screen and in memory"
    return check


def width(text):
    return sum(1 if ord(c) < 0x2000 or 0xFF61 <= ord(c) <= 0xFF9F else 2 for c in text)


def history(s):
    s.send(': x ." 日本語" ;\r', 0.5)
    s.send("x\r", 0.5)
    s.send(UP, 0.3)
    s.send(UP, 0.3)
    x, y, lines = s.screen()
    line = ': x ." 日本語" ;'
    return lines[y] == line and x == width(line) and "x 日本語 ok" in lines[y - 1], repr(lines[y - 1:y + 1])


def restored(s):
    """The console has its old code page again after Gforth."""
    s.send("bye\r", 1.2)
    text = "\n".join(s.screen()[2])
    return text.count("932") >= 2, "code page before and after Gforth"


def checks(command):
    return [
        ("typing", command, edit(("d あ", "d あ", 4), ("い漢字", "d あい漢字", 10), ("ab", "d あい漢字ab", 12))),
        ("backspace", command, edit(("d あい漢a", "d あい漢a", 9), (BS, "d あい漢", 8), ([BS], "d あい", 6),
                                    ([BS], "d あ", 4), ([BS, "x"], "d x", 3))),
        ("backspace in the line", command, edit(("d あいう", "d あいう", 8), ([LEFT], "d あいう", 6),
                                                 ([BS], "d あう", 4), (["え"], "d あえう", 6))),
        ("cursor", command, edit(("d あaい", "d あaい", 7), ([LEFT], "d あaい", 5), ([LEFT], "d あaい", 4),
                                 ([LEFT], "d あaい", 2), ([RIGHT], "d あaい", 4), (["ん"], "d あんaい", 6))),
        ("half-width kana", command, edit(("d ｱｲｳ", "d ｱｲｳ", 5), ([BS], "d ｱｲ", 4))),
        ("history", command, history),
        ("code page", f'cmd /k "chcp 932 & {command} & chcp"', restored),
    ]


if __name__ == "__main__":
    sys.exit(pseudo_console.main(checks))
