# Windows Native Build Notes

This repository is a fork of
[forthy42/gforth](https://github.com/forthy42/gforth) that adds a native
Windows build, runtime fixes for interactive terminals, and an Inno Setup
installer flow.  The current fork release is based on `Gforth 1.0.2`
and is versioned as `1.0.2+fukuyori.4.1`.

For the root causes, implementation changes, and verification performed for
this release, see `WINDOWS-RELEASE-3.1.md`.

The goal is to build and package `gforth.exe` on Windows without depending on
MSYS2 or MinGW at runtime.

## Goals

The Windows-native work has four practical goals:

- build `gforth.exe` with a native Windows toolchain
- keep the self-hosted bootstrap flow working on Windows
- make the interactive REPL behave correctly in Windows Terminal and WezTerm
- produce a per-user installer that ships only the files needed at runtime

The implementation keeps the existing Gforth tree mostly intact.  Instead of
replacing the Unix-oriented build, it adds a Windows compatibility layer,
PowerShell build scripts, and targeted runtime fixes.

## Build Entry Points

Native build:

```powershell
.\scripts\build-native.ps1
```

If an official full-image Gforth is installed under `Program Files`, the
script can use it to regenerate bootstrap artifacts.  Otherwise, the normal
command compiles from the generated artifacts already present in the source
tree.  The fork installed under `%LOCALAPPDATA%\Programs\Gforth` is deliberately
not selected because its compact image cannot host `prims2x.fs` or the cross
compiler.

The C sources are compiled with `-O2`.  Pass `-Optimize O0` (or `O1`, `O3`) to
choose another level, e.g. for debugging the engine.

To explicitly prevent use of any bootstrap Gforth:

```powershell
.\scripts\build-native.ps1 -SkipBootstrap
```

`-SkipBootstrap` compiles the engine from the already-present generated files
(`engine/*.i`, `kernel/prim.fs`, `kernel/aliases.fs`, `prim.b`,
`kernl64l.fi`) instead of regenerating them.  See "Bootstrap requirements
after an upstream sync" below for when this is needed and how to produce
those files.

Native build with the Phase 6 advanced-interactive readiness checks:

```powershell
.\scripts\build-native.ps1 -CheckAdvancedInteractive -ProbeAdvancedInteractive
```

Native build with the reduced Windows interactive release checks:

```powershell
.\scripts\build-native.ps1 -CheckWindowsInteractiveRelease
```

These optional checks do not change the default Windows startup path.  They
report whether the current native image can see advanced interactive words such
as `ekey`, `history-cold`, `locate`, `see`, whether an advanced image build
path is currently available, and whether the reduced interactive release stack
still passes.

To build the current advanced-image candidate after a native build:

```powershell
.\scripts\build-advanced-interactive-image.ps1
```

The script writes `build/native/gforth-advanced.fi` only after the generated
image passes a smoke test.  The default `build/native/gforth.fi` remains on the
reduced `kernel/saccept.fs` path.

To include full upstream `ekey.fs` in the advanced image:

```powershell
.\scripts\build-advanced-interactive-image.ps1 -IncludeEkey
```

To include full upstream `ekey.fs` and `history.fs` in the advanced image:

```powershell
.\scripts\build-advanced-interactive-image.ps1 -IncludeHistory
```

To check the generated advanced image directly:

```powershell
.\test\windows\check-advanced-image-runtime.ps1
```

The advanced runtime check verifies both absolute forward-slash
`GFORTHHIST` paths and relative names such as `.gforth-advanced-history`.
`history.fs` creates parent directories only when the selected history path has
a parent component, so a relative history filename is created as a file, not as
a same-named directory.

The temporary runtime-loader entrypoint is:

```powershell
$env:GFORTH_WIN_ADVANCED = "1"
.\build\native\gforth.exe .\windows-interactive-advanced.fs -e 'bye'
Remove-Item Env:\GFORTH_WIN_ADVANCED
```

At this stage it only reports readiness.  It does not activate the advanced
editor stack.  With `GFORTH_WIN_ADVANCED=1`, it also loads the reduced-safe
`status-line.fs` and `locate1.fs` paths before reporting.
Set `GFORTH_WIN_ADVANCED_QUIET=1` when a script needs to inspect post-loader
words without the human-readable readiness report.

To classify the current advanced-interactive blockers:

```powershell
.\test\windows\classify-advanced-interactive-blockers.ps1 -RepeatCount 3
```

This reports whether failures are missing words, startup/build-context
dependencies, image-builder mismatches, or compact-image compile limitations.
In the current `fukuyori.3.1` state, `status-line.fs` and
`locate1.fs` are safe to `require` in the compact image, but the `locate` word
itself is still absent until the full locate startup context or the advanced
image is used.  The advanced image built with `-IncludeHistory` currently
exposes `savesystem`, `ekey`, `k-left`, `k-f1`, `k-winch`, `history-cold`,
`edit-terminal`, `bindkey`, `see`, `locate`, and `+status`.  The advanced
runtime probe also checks `see interpret`, `see dup`, `locate interpret`,
`locate +`, and `see` / `locate` on a temporary file-sourced definition.
It also checks the first status-bar contract in the advanced image:
`status-terminal-ready?`, `GFORTH_WIN_STATUS=1` bootmessage opt-in,
explicit `+status .status .unstatus -status`, stack-value redraw without the
smart-stack crash, and status redraw after `see` / `locate`.  The advanced
PageUp/PageDown console probe also enables `+status` and injects real
`VK_PRIOR` / `VK_NEXT` key events to verify that status redraw does not break
history navigation.
The status line normalizes embedded `LF` and `CR` from status producers before
padding, so Windows `CRLF` output from `.s` does not erase the left-side stack
display.
Status-bar activation remains an advanced-path opt-in target and should not be
enabled directly from the compact image.

The advanced image build restores `kernel/accept.fs` before loading
`ekey.fs` and `history.fs`; this is required so arrow and paging keys use the
full editor path instead of the reduced `kernel/saccept.fs` path.  Native
Windows console input maps Left, Right, Home, End, Up, Down, PageUp, and
PageDown into full-editor navigation.  For real Windows console key events,
the native engine returns Gforth ekey codes directly for cursor and paging
keys; for VT/raw escape input, PageUp and PageDown are normalized to the same
short history-navigation sequences as Up and Down.  Full-history navigation in
this path depends on `GFORTHHIST` pointing at a writable file; relative
filenames without a slash are supported.  The reduced
`GFORTH_WIN_INTERACTIVE=1` Up/Down/PageUp/PageDown behavior was already fixed
in `fukuyori.2.2`; the current advanced image fix is the separate full
`ekey.fs` / `history.fs` path.  If an older run created
`.gforth-advanced-history` as a directory, remove that stale directory before
testing the advanced image; the history path must be a file.

Release build:

```powershell
.\scripts\regen-bootstrap.ps1             # when needed (see below)
.\scripts\build-release.ps1 -SkipNative    # preflight, advanced image, staging
```

`-SkipNative` reuses `build/native`, so `build-release.ps1` first runs
`scripts/release-preflight.ps1`, which stops when the engine, the kernel image
or the version are not current (`-AllowStale` turns the failures into
warnings).  Without `-SkipNative` the script runs `build-native.ps1` itself.

The release build step produces:

- `build/native/gforth.exe`
- `build/native/gforth-ditc.exe`
- `build/native/gforth.fi`
- `build/native/gforth-advanced.fi`
- `build/installer/stage/`

Create the installer from the staged release build.  `-Sign` signs
`gforth.exe` and `gforth-ditc.exe`, the uninstaller and the setup program with
the certificate named by `CODESIGN_CERT`:

```powershell
$env:CODESIGN_CERT = "<subject name of the code-signing certificate>"
.\scripts\build-installer.ps1 -Sign
```

The installer build produces:

- `build/installer/output/gforth-native-<version>-x64-setup.exe`

For the staged recovery plan for richer Windows interactive behavior, see
`WINDOWS-INTERACTIVE-PLAN.md`.

## Bootstrap Requirements After an Upstream Sync

After merging upstream changes that touch `prim`, `kernel/`, or the startup
libraries, the generated artifacts (`engine/*.i`, `kernel/prim.fs`,
`kernel/aliases.fs`, `kernl64l.fi`) must be regenerated before the engine is
rebuilt.  The generators (`prims2x.fs` and the `cross.fs` kernel build) need
a **full-image** Gforth as host:

- The fork's installed `gforth.fi` is a compact kernel-only image.  It lacks
  `vocabulary`/`environment?`, so `kernel/main.fs` tries to `require
  startup.fs` into the host, which replaces `included` with the
  terminal-protocol version from `kernel/saccept.fs` and breaks all further
  file loading.  Do not use it as a bootstrap host.
- `gforth-advanced.fi` has the same terminal-protocol `included` and is
  equally unusable for builds.

Supported bootstrap hosts, in order of preference:

1. **WSL Gforth** (used for the 20260708 sync).  Any reasonably recent full
   Gforth in WSL can regenerate everything against the Windows-target
   configuration files (`machpc.fs` is already generated with
   `true DefaultValue crlf`, so the cross-built kernel keeps CRLF newlines):

   ```powershell
   .\scripts\regen-bootstrap.ps1   # runs scripts/regen-bootstrap-wsl.sh in WSL,
                                   # then build-native.ps1 -SkipBootstrap,
                                   # then copies kernl64l.fi to build\native\gforth.fi
   ```

   The WSL part needs `gforth` (full image), `m4` and `python3`; it mirrors
   `Generate-BootstrapArtifacts` in `build-native.ps1` (prim.b, `engine/*.i`,
   `kernel/{prim,aliases}.fs`, and the cross-built `kernl64l.fi`).  Use
   `-SkipBuild` to regenerate only.  Afterwards rebuild the advanced image.

2. **Official Windows Gforth** (`C:\Program Files (x86)\gforth\gforth.exe`),
   when installed: pass it as `-BootstrapExe`; it is a full image and hosts
   the generators directly.

3. **Upstream snapshot tarball** artifacts: a matching
   `gforth-<version>.tar.xz` ships pre-generated `engine/*.i`,
   `kernel/prim.fs`, `kernel/aliases.fs`, and `kernl*.fi`.  These match the
   upstream `prim`, so any fork-side `prim` changes must be re-applied to
   `engine/prim.i` by hand, and the tarball kernel lacks the fork's
   `kernel/accept.fs` console handling — use it only to break the
   chicken-and-egg cycle, then cross-build the real fork kernel with the
   resulting engine or WSL.

## Port Summary

### 1. Windows compatibility layer

The engine expects a Unix/POSIX environment and headers such as `unistd.h`,
`dirent.h`, `pwd.h`, `termios.h`, `sys/mman.h`, `sys/ioctl.h`,
`sys/resource.h`, and `sys/time.h`.  Windows does not provide these directly.

To bridge that gap, this fork adds a compatibility layer under:

- `compat/win32/include`
- `compat/win32/src/win32_compat.c`

This layer provides the minimum runtime surface needed by the engine, including:

- POSIX-like file and directory access
- `mmap`/`munmap` style helpers
- `gettimeofday` and `getrusage` equivalents
- `getpwuid` and `getpwnam` style account lookup
- terminal-related shims
- signal compatibility, including `SIGWINCH`

Signal emulation (`sigaction()` in `win32_compat.c`):

- The C runtime resets a handler to `SIG_DFL` on every delivery, but Gforth
  relies on `sigaction()` semantics (a fault becomes a Forth exception and the
  handler stays installed).  The handler is kept in a table and the runtime
  gets a trampoline that re-arms itself before calling it.  Without this the
  second invalid memory access terminated the process; `see` probes literals as
  addresses and crashed on most words.
- `SA_SIGINFO` handlers get a `siginfo_t` built from the exception record: the
  faulting address (`si_addr`, via the runtime's `__pxcptinfoptrs()`) and POSIX
  `FPE_*` codes (defined in `compat/win32/include/signal.h`).  Stack faults are
  therefore reported as on Unix: stack underflow -4, stack overflow -3, return
  stack overflow -5 (invalid memory access -9).
- The C runtime does not deliver integer division by zero (or `INT_MIN / -1`)
  as `SIGFPE`.  A top-level exception filter, chained like the runtime's own
  `SIGSEGV` path, hands both to the `SIGFPE` handler: `1 0 /` throws -10,
  `INT_MIN -1 /` throws -11.

The template `compat/win32/native-config.h.in` also carries Windows-specific
build properties used by the native build.

### 2. Native build script

`scripts/build-native.ps1` is the native build entry point.  It replaces the
usual Unix `configure`/`make` path with a PowerShell-driven build that can run
on a normal Windows installation.

The script is responsible for:

- locating the bootstrap `gforth.exe`
- locating the bootstrap image when needed
- locating `m4.exe` when available
- generating primitive tables and kernel-generated files
- compiling the compatibility layer and engine objects
- linking the indirect-threaded runtime as `build/native/gforth.exe`
- linking the doubly indirect-threaded image builder as
  `build/native/gforth-ditc.exe`
- copying the generated image to `build/native/gforth.fi`
- optionally running the Phase 6 advanced-interactive readiness and image
  probe checks when `-CheckAdvancedInteractive` or `-ProbeAdvancedInteractive`
  is specified
- optionally running the reduced Windows interactive release checks when
  `-CheckWindowsInteractiveRelease` is specified

The build is still partially self-hosted, so a working Gforth remains part of
the bootstrap path.

### 3. Image handling

The executable expects `gforth.fi` by default.  The native build now ensures
that the generated image is copied into that name, so this works directly:

```powershell
.\build\native\gforth.exe
```

The Windows runtime deliberately uses the indirect-threaded engine.  The
previous direct-threaded build ran `compile-prims` while loading or extending
an image and could fail with access violation `-9` for some randomized memory
layouts.  The indirect-threaded engine does not use that conversion path.

Advanced images are created with `gforth-ditc.exe`, the doubly
indirect-threaded image builder required for independent code, xt, and label
relocation bases.  Building both intermediate images with the normal runtime
creates only a data-relocatable image.  Such an image embeds the runtime
primitive checksum and code addresses, so it becomes invalid when Windows
ASLR places `gforth.exe` at a different address after a reboot.  Both the
release build and installer-time `generate-advanced.ps1` use the DITC builder
and reject output that reports identical image bases.

On Windows, the image-loading path in `engine/main.c` also falls back to
`fread()` when file-backed mapping is not available.  That avoids startup
failures caused by incomplete image mapping assumptions.

## Interactive Console Fixes

The most visible runtime issues during the port were all around Enter handling
and terminal echo.

### Symptoms

Before the current fixes, interactive use on Windows could show problems such
as:

- one Enter being processed twice
- an extra empty `ok`
- line breaks appearing incorrectly in Windows Terminal or WezTerm
- input echo showing up in the wrong place

### What changed

The current implementation fixes those problems in three layers.

First, `engine/main.c` switches `stdin`, `stdout`, and `stderr` to binary mode
on `_WIN32`.  Gforth already emits Windows newlines explicitly, so this avoids
the C runtime rewriting `\n` again and turning a logical newline into
`CR CR LF`.

Second, `engine/io.c` now treats the Windows console as a key-by-key input
source under Gforth's control:

- `prep_terminal()` clears `ICANON` and `ECHO` for Windows TTY input
- `getkey()` normalizes `CRLF` and `LFCR` into a single logical newline
- the same newline normalization is also applied to non-TTY stream input

This keeps Enter as one logical action and makes the REPL handle Windows
terminal input consistently.

Third, `kernel/saccept.fs` uses the simple `accept` loop on Windows too, rather
than delegating to `read-line`.  For non-TTY input, it also disables Gforth's
self-echo so terminal emulators do not show a second copy of the typed line.

Together, these changes make the REPL behave as expected in both Windows
Terminal and WezTerm.

### Current interactive differences from upstream

The current Windows-native path intentionally favors predictable console
behavior over the full upstream interactive editing stack.

At startup, Windows uses `kernel/saccept.fs` instead of the usual
`ekey.fs` plus `history.fs` path.  In practice, that means the Windows-native
REPL currently uses a simpler character-by-character `accept` loop rather than
the richer upstream command-line editor.

Compared with the normal upstream startup path, the following areas are
currently reduced or missing on Windows-native builds:

- command history loading, saving, and navigation
- the higher-level command-line editing layer from `history.fs`
- VT100/ANSI escape sequence handling from `ekey.fs`
- arrow-key and other extended-key driven editing behaviors that depend on
  `ekey.fs`
- resize-driven terminal UI behavior that depends on `ekey` events such as
  `k-winch`

This is a deliberate tradeoff in the current port.  The simpler Windows input
path avoids the double-Enter, double-echo, and newline translation problems
that showed up when trying to use the upstream interactive stack unchanged in
Windows Terminal and WezTerm.

The status line is only partially disabled.  Windows-native startup does not
load `status-line.fs` directly, so the status bar is not part of the default
Windows startup experience.  However, the file is still present in the tree and
can still be pulled in indirectly by other source files such as `locate1.fs`.

### Restoration feasibility and rough effort

Based on the current Windows-native implementation, not all of the reduced
interactive features have the same restoration cost.

Lower-effort candidates:

- small improvements inside `kernel/saccept.fs`
- keeping the reduced interactive release checks and documentation current
- small polish to the existing opt-in reduced history and key handling

These are comparatively lightweight because they stay on the current
`kernel/saccept.fs` path and do not require the full upstream editor stack.

Medium-effort candidates:

- restoring some history behavior without restoring the full upstream editor
- cleaning up the interaction between `locate1.fs` and `status-line.fs` on
  Windows
- restoring limited locate-time navigation with simple keys rather than the
  full `ekey` stack

These are more involved because the upstream locate and history experience is
partly coupled to the richer editor and key handling layers.

Higher-effort candidates:

- restoring the advanced image or advanced startup foundation needed by the
  full upstream stack
- restoring the full upstream `history.fs` line editor on Windows-native builds
- restoring broad arrow-key, paging-key, and other extended-key behavior from
  `ekey.fs`
- restoring `see.fs` and the base `locate` word with their full startup
  context
- enabling a visible, useful status bar that coexists with full history redraw,
  locate, and resize handling
- any further resize-driven interactive behavior beyond the status-bar redraw
  (see "Window resize detection" above for what exists)

These are the expensive items because the current Windows-native port
deliberately replaced the upstream `ekey.fs` plus `history.fs` startup path
with the simpler `kernel/saccept.fs` path in order to avoid double-Enter,
double-echo, and newline translation problems.

As a rough planning guide:

- low effort: about half a day to two days
- medium effort: about one to four days
- high effort: about three to nine days, depending on how much upstream editor
  behavior needs to be restored and verified

In practice, the safest order is:

1. small `saccept.fs` improvements
2. reduced interactive opt-in checks and release hygiene
3. advanced image/startup foundation
4. full `ekey.fs` in the advanced path
5. full `history.fs` in the advanced path
6. `see.fs` and full `locate` in the advanced path
7. visible status-bar restoration after full editor redraw is stable

The longer-term staged recovery plan has since been rewritten around a
Unix-like terminal contract for Windows.  See
`WINDOWS-INTERACTIVE-PLAN.md`.

### Output newline normalization

Terminal emulators that sit on top of ConPTY, such as WezTerm, were especially
sensitive to the old text-mode behavior.  With text-mode standard streams, each
`\n` byte in an existing `CRLF` pair could be rewritten again, producing
`CR CR LF`.

Keeping the standard streams in binary mode preserves Gforth's own newline
handling and makes terminal output land as plain `CRLF`.

## Installer and Distribution Layout

The Windows-native packaging flow is built around these files:

- `scripts/build-release.ps1`
- `scripts/stage-native-dist.ps1`
- `scripts/build-installer.ps1`
- `installer/gforth-native.iss`

### Staging

`scripts/build-release.ps1` creates the native runtime outputs, builds the
advanced interactive image, and creates `build/installer/stage`.
`scripts/stage-native-dist.ps1` is the lower-level staging helper used by the
release build.

The staged tree focuses on runtime content:

- `gforth.exe`
- `gforth-ditc.exe` (used by installer-time advanced-image generation)
- `gforth.fi`
- root `.fs`, `.fb`, and `.4th` files
- selected top-level documentation files
- `compat`
- `kernel`
- `unix` files needed for runtime loading
- `wordlibs` runtime support files

Large development-oriented trees such as `arch`, `doc`, and `engine` are not
shipped in the installer stage.

### Inno Setup

`installer/gforth-native.iss` builds a per-user x64 installer.

Important installer choices:

- install location is `{localappdata}\Programs\Gforth`
- no administrator privileges are required
- PATH modification is optional and unchecked by default
- a desktop shortcut is optional and unchecked by default
- the installer can launch Gforth after installation (`gforth-advanced.cmd`,
  advanced mode)
- `gforth-advanced.fi` is generated at install time from `[Code]`
  (`GenerateAdvancedImage`, running `generate-advanced.ps1`); if the generation
  fails, or the image is missing afterwards, the installer shows a message with
  the exit code and the log path (`generate-advanced.log` in the install
  directory), and `gforth-advanced.cmd` says that it started in plain mode
- with `build-installer.ps1 -Sign` the `SignTool`/`SignedUninstaller`
  directives are active, so the setup program and the uninstaller are signed
  (see "Signing" in the README)

The installer consumes the staged tree recursively, so the staging step defines
the contents of the final package.

## Files Most Directly Involved

The core Windows-native work is concentrated in:

- `compat/win32/include/*`
- `compat/win32/src/win32_compat.c`
- `compat/win32/native-config.h.in`
- `compat/win32/glibc-math/*` (math functions from glibc 2.43, for the same
  results as Gforth on Linux; LGPL 2.1 or later, MIT and Sun licenses, see its
  `README.md`)
- `engine/io.c`
- `engine/main.c`
- `kernel/saccept.fs`
- `scripts/build-native.ps1`
- `scripts/build-release.ps1`
- `scripts/stage-native-dist.ps1`
- `scripts/build-installer.ps1`
- `installer/gforth-native.iss`

## Known Limitations

This fork establishes a native Windows build and packaging path, but it does
not claim that every Forth source file in the repository is fully validated in
the Windows-native configuration.

In particular:

- the build remains bootstrap-dependent on a full-image Gforth for regenerating
  `prim.b`, `engine/*.i` and `kernl64l.fi` (`scripts/regen-bootstrap.ps1` uses
  one in WSL); ordinary rebuilds do not need it
- fault details for `SA_SIGINFO` handlers come from the C runtime
  (`__pxcptinfoptrs()`), which ties the signal emulation to the Microsoft
  runtime the engine is linked against
- `gforth.fi` treats every byte as a character; only the advanced image edits
  Japanese and other non-ASCII text correctly
- `xc-width` is 1 for emoji, but terminals show them two columns wide, so the
  line editor misplaces the cursor after an emoji
- the math words give the same results as Gforth on x86-64 Linux with glibc
  2.43; other versions of glibc may differ in the last bit
- `c-library` does not work: `end-c-library` calls `libtool`, which native
  Windows does not have, and stops with `libtool compile failed` (issue #2);
  `open-lib` works
- some optional library-loading paths are still Unix-oriented
- the installer packaging focuses on runtime use, not a full development tree

The current target is a reliable native executable, a usable interactive REPL,
and a reproducible Windows installer flow.

## Verification Commands

Regression tests (upstream's test suite and `test/windows`; needs
`build/native/gforth-advanced.fi`):

```powershell
.\test\windows\run-tests.ps1
```

The script lists the known failures with their reasons and exits with 1 only
for new ones.

Basic smoke test:

```powershell
.\build\native\gforth.exe -e '1 2 + . cr bye'
```

Reduced interactive probe:

```powershell
.\test\windows\probe-reduced-interactive.ps1
```

The older `.\test\windows\probe-saccept-history-persistence.ps1` name remains
available as a compatibility entrypoint.

Reduced interactive release check:

```powershell
.\test\windows\check-windows-interactive-release.ps1
```

To include a native rebuild first:

```powershell
.\test\windows\check-windows-interactive-release.ps1 -Build
```

Alternatively, request the same release checks from the native build entrypoint:

```powershell
.\scripts\build-native.ps1 -BootstrapExe "C:\Program Files (x86)\gforth\gforth.exe" -CheckWindowsInteractiveRelease
```

To print only the manual Windows Terminal and WezTerm checklist:

```powershell
.\test\windows\check-windows-interactive-release.ps1 -ManualChecklistOnly
```

To inspect how real console keys reach the native engine:

```powershell
.\test\windows\show-win-key-codes.ps1
```

Press Up, Down, PageUp, and PageDown.  With the Windows console extended-key
translation active, Up should begin with `27 91 65`, Down with `27 91 66`,
PageUp with `27 91 53 126`, and PageDown with `27 91 54 126`.
If normal keys such as `a` print but the arrow keys do not, the console-input
translation layer is not receiving KEY_EVENT records in that terminal session.
The default probe count is `15`, enough to consume `a`, Up, Down, PageUp, and
PageDown without leaving trailing escape bytes in the parent shell.

To automate the advanced-image PageUp/PageDown check from an interactive
Windows Terminal or WezTerm session:

```powershell
.\test\windows\probe-advanced-page-keys-console.ps1
```

This probe launches the advanced image without redirecting stdin, injects
`ESC [ 5 ~`, split CSI tails, and real `VK_PRIOR` / `VK_NEXT` console key
events into the console input buffer with `WriteConsoleInputW`, and fails if
PageUp/PageDown do not recall or clear history or if `5~` / `6~` leaks into the
output.  It must be run from a real interactive console host; redirected or
API-hosted shells cannot provide a writable console input handle.

Opt-in reduced history persistence:

```powershell
$env:GFORTH_WIN_HISTORY = "1"
$env:GFORTH_WIN_HISTORY_FILE = ".gforth-history"
.\build\native\gforth.exe
```

When `GFORTH_WIN_HISTORY` is unset, the default Windows interactive path does
not write a history file.

Opt-in reduced history navigation:

```powershell
$env:GFORTH_WIN_HISTORY_NAV = "1"
$env:GFORTH_WIN_HISTORY_FILE = ".gforth-history"
.\build\native\gforth.exe
```

In this reduced mode, `Ctrl-P` on an empty input line recalls the last line from
the selected history file.  Full multi-entry history navigation is still
reserved for a later phase.

Opt-in selected `ekey` escape sequences:

```powershell
$env:GFORTH_WIN_EKEY = "1"
$env:GFORTH_WIN_HISTORY_NAV = "1"
$env:GFORTH_WIN_HISTORY_FILE = ".gforth-history"
.\build\native\gforth.exe
```

In this mode, ANSI Up recalls the last history line.  ANSI Down, PageUp, and
PageDown are consumed safely as placeholders instead of being inserted as
literal escape text.

Opt-in compact resize marker:

```powershell
$env:GFORTH_WIN_WINCH = "1"
.\build\native\gforth.exe
```

In this mode, a pending `winch?` flag is surfaced internally as `k-winch`,
consumed by the compact editor path, and used to refresh `form` without
inserting text into the input buffer.

Character encoding (advanced image):

If none of `LC_ALL`, `LC_CTYPE` and `LANG` is set, Gforth uses UTF-8 on Windows
(`utf-8.fs`).  With UTF-8 it switches the console to code page 65001 and
restores the old code page when it exits (`gforth_win32_utf8_console` in
`engine/io.c`).  Programs started with `system` see code page 65001, too.  Set
`LANG=C` to keep the code page of the console; every byte is then a character.
`python test/windows/check-japanese-input.py` checks the line editor with
Japanese text.

Window resize detection (console size watcher):

Windows never raises `SIGWINCH`, so `rows`/`cols` (and therefore `form`, `rows`,
`cols` and the status-bar width) used to keep the size read at startup.  While
Gforth reads the console (`engine/io.c`, `getkey`), a watcher thread re-reads
the console size every 40 ms.  On a change it updates `rows`/`cols`, raises
the `winch?` flag and sets an event.  `getkey` waits for that event and for
console input at the same time, and returns `EINTR` on a change like a
`SIGWINCH`-interrupted read on Unix.  It reads key events
(`ReadConsoleInputW`) and converts them to bytes itself; it must not interrupt
a blocked read with `CancelSynchronousIo`, because every interrupted read
swallows a later key.  `ekey` then returns `k-winch`, and the
advanced editor calls the `win-winch-hook` defer (`kernel/accept.fs`), which
`status-line.fs` sets to `status-winch`: it waits until the size has been stable
for 250 ms or a key is pressed, erases everything below the edited line (the
terminal re-wraps the screen on a resize, so stale copies of the bar can be
anywhere below it) and draws the bar for the new width in the last line.  The
text of the bar takes at most 3/4 of the width, because a full line would be
wrapped in a narrower window.

With text in its last line, the terminal takes the screen for full: when it
wraps lines, it pushes text out at the top, even if there are empty lines above
the bar.  In that case `getkey` keeps a copy of the text before it waits, and
`status-winch` writes it again for the new size (`gforth_win32_repaint` in
`engine/io.c`).  The editor's own stack cells are hidden while the hook runs, so the
bar shows only the user's stack.

- The watcher starts on the first console read, only when stdin and stdout are
  both consoles.  Set `GFORTH_WIN_NO_WINSIZE_WATCH` to disable it.
- WezTerm moves a cursor in the first column up by one line on every change of
  the width, and moves the text when it joins wrapped lines above the window.
  So in WezTerm a full screen is written again, too.
- Text that is written again has the 16 console colors, and a line that was
  wrapped at a space stays in two lines when the window gets wider.
- `python test/windows/check-console-resize.py` checks key input, the position
  of the input line, the text and the status bar while a pseudo console is
  resized.  `--conpty` runs it with the `conpty.dll` of a terminal.
- `kernel/accept.fs` is compiled into the kernel image, so changing it needs
  `.\scripts\regen-bootstrap.ps1` before rebuilding the advanced image.

Integrated reduced interactive mode:

```powershell
$env:GFORTH_WIN_INTERACTIVE = "1"
$env:GFORTH_WIN_HISTORY_FILE = ".gforth-history"
.\build\native\gforth.exe
```

This single opt-in enables the reduced history persistence, `Ctrl-P`/ANSI Up
history recall, selected escape-sequence handling, and compact `k-winch`
handling.  The individual flags remain available for narrower testing.

Interactive startup:

```powershell
.\build\native\gforth.exe
```

Recreate the installer from an existing native build:

```powershell
.\scripts\build-release.ps1 -SkipNative
$env:CODESIGN_CERT = "<subject name of the code-signing certificate>"
.\scripts\build-installer.ps1 -Sign
```
