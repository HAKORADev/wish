<p align="center">
  <img src="assets/wish-logo.svg" alt="wish Logo" width="192" height="192"/>
</p>

<h1 align="center">wish</h1>

<p align="center">
  <strong>Native &bull; Bash-flavoured &bull; Pure C</strong><br/>
  A bash-flavoured shell for Windows — one terminal exe, tools loaded on demand.
</p>

<p align="center">
  <a href="https://github.com/HAKORADev/wish/releases/latest">
    <img src="https://img.shields.io/badge/%F0%9F%93%A6%20Release-v0.5.0-green?style=for-the-badge" alt="Latest Release"/>
  </a>
  <a href="https://github.com/HAKORADev/wish/blob/main/LICENSE">
    <img src="https://img.shields.io/badge/%E2%9A%96%EF%B8%8F%20License-MIT-blue?style=for-the-badge" alt="MIT License"/>
  </a>
  <img src="https://img.shields.io/badge/%F0%9F%A7%A9%20Language-C11-teal?style=for-the-badge" alt="C11"/>
</p>

---

**Jump to:** [What is wish?](#what-is-wish) · [Features](#features) · [Install](#install) · [Quick Start](#quick-start) · [The Tools](#the-tools) · [Build from Source](#build-from-source) · [Honest Scope](#honest-scope) · [Contributing](#contributing)

---

## What is wish?

**wish** is a bash-flavoured shell for Windows, written in pure C — no Rust, no runtime, no
scripting engine to install. The main exe **is** the terminal: a REPL with history, pipes,
redirections, `if`/`for`/`while`/`case`/functions, arrays, arithmetic and `$( )` command
substitution, all speaking the bash grammar you already know. Everything else — the classic
Unix tools — lives in **wtools.exe** beside it and is loaded on demand: the first time a
script says `ls`, wish finds the applet beside its own exe and runs it. No environment to
activate, no dotfiles ceremony.

wish aims at *the comfortable middle* of bash: the parts you actually type every day, probed
against real GNU bash 5.2 with live diffs, and everything it does not do yet is stated in
plain words instead of erroring silently.

## Features

- **A bash grammar you can trust** — pipes, `&&`/`||`, `;`, quoting, globs, heredocs,
  `if`/`elif`/`else`, `for`/`while`/`until`, `case`, `[[ ]]`, functions with `local`,
  subshells `( )`, command substitution `$( )` and backticks, arithmetic `$(( ))`.
- **Arrays and slices** — `arr=(a b c)`, `${arr[@]}`, `${#arr[@]}`, `${arr[@]:o:l}` slices,
  negative subscripts, `${@:o:l}` positional slices where offset 0 is `$0`.
- **The operator forms that matter** — `${v:-w}`, `${v:=w}`, `${v:+w}`, `${v?msg}` with
  bash's abort semantics (`?` ends a non-interactive script with rc 1), `${#v}`, prefix/
  suffix trims, `declare`/`typeset` with `-a -i -r -x -p`.
- **Errors that behave like bash** — a hard expansion error aborts the command (rc 1),
  not the whole session; `$?` matches; live-diff batteries pin the behavior against real
  bash on this machine.
- **Tools loaded on demand** — 40+ Unix applets (ls, cat, grep, sed, sort, find, ...) ship
  as one multi-call `wtools.exe`; wish spawns an applet by name when a command is not a
  builtin, so `PATH` stays clean and the tools start instantly.
- **A real installer** — `setup.exe` puts everything into `Program Files\wish`, adds the
  folder to PATH, associates `.sh` with wish, writes your `%APPDATA%\wish\wishrc`, pins a
  Start Menu shortcut, registers an Apps entry — and writes `uninstal.data`, the manifest
  `uninstal.exe` reads to remove exactly what was installed.
- **UTF-8 all the way down** — wide Win32 APIs inside, UTF-8 in and out.
- **285 unit checks + live oracle batteries** — the CI compiles on Windows and Linux and
  runs the same checks on both.

## Install

📦 **Pre-built binaries available** — no compiler, no runtime, no setup beyond double-click.
Grab the [latest release](https://github.com/HAKORADev/wish/releases/latest), extract, run
`setup.exe`.

| Platform | File | Notes |
|----------|------|-------|
| Windows (x86_64) | `wish-0.5.0-win-x64.zip` | wish.exe + wtools.exe + setup.exe + uninstal.exe |
| Windows (x86_64) | `wish-0.5.0-win-x64.zip` | the same zip is the installer bundle — run `setup.exe` from it |

The installer needs one UAC prompt (it writes into `Program Files\wish`); without elevation
it falls back to `%LOCALAPPDATA%\Programs\wish`. Everything it touches is written down in
`uninstal.data` next to `uninstal.exe` — removal is exact, not a guess.

## Quick Start

```text
C:\> wish
wish 0.5.0 — a bash-flavoured POSIX-style shell for Windows; not GNU bash
$ echo hello {a..e} | tr -d ' '
hello
$ a=(one two three)
$ echo "${a[@]:1:2}" | sed 's/two/2/'
2 three
$ for f in *.md; do wc -l "$f"; done
$ find . -name '*.md' -o -name '*.txt' -print
$ exit
```

Run a script the bash way:

```text
C:\> wish script.sh arg1 arg2
```

Or double-click a `.sh` file — the installer already taught Explorer to open it with wish.

## The Tools

`wtools.exe` is one binary that answers to many names — the busybox trick, done with the
applets a Windows shell actually misses:

```text
basename cat cp cut date df dirname du env false find grep head ln ls mkdir mv nl printf
pwd readlink realpath rm rmdir sed seq sleep sort stat tac tail tee touch tr true uniq
wc which xargs yes
```

`sed` speaks `s/…/…/` with `&`, `\0` and the `\1..\9` capture refs; `find` is GNU's
expression tree (`!` `-a` `-o` `( )`, `-print`/`-delete` in evaluation order); `grep`
speaks classes, `-E` alternation with leftmost-longest matching, `-w`, `-o`. Each applet's
honest subset is printed by `wtools` with no arguments.

## Build from Source

```bash
# Linux (the POSIX half builds and runs the full test harness)
git clone https://github.com/HAKORADev/wish.git
cd wish
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/wish -c 'echo wish is ready'

# Windows (MSVC or MinGW via CMake)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The C is plain C11 — `gcc`, `clang` and MSVC all compile it. There is no dependency beyond
the C runtime: no Rust toolchain, no package manager, no interpreter.

## Honest Scope

wish is not GNU bash, and it says so on every banner:

- all variables are exported (no shell-only variables; `local` gives function-scoped shadows)
- IFS is fixed to space/tab/newline; arrays are 0-based, dense with unset holes
- no `trap`, `getopts`, aliases beyond `alias`/`unalias`, job tables, `${v/p/r}`,
  `[[ =~ ]]`, process substitution or line editing beyond the console's own backspace
- functions cannot run inside pipelines or with redirections on Windows (no fork there)
- pattern-side regex backreferences are out of the engine; `sed`'s replacement speaks
  `\1..\9`, the pattern does not

The changelog records every change as it lands, the same way the code moves.

## Contributing

Issues and PRs are open. Keep patches small, keep the changelog line next to the change,
and keep the batteries green (`ctest` after every touch). MIT licensed — see
[LICENSE](LICENSE).
