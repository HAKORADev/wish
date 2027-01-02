<p align="center">
  <img src="assets/wish-logo.png" alt="wish" width="180" height="180"/>
</p>

<h1 align="center">wish</h1>

<p align="center">
  A bash-flavoured shell for Windows in C. One exe: the terminal, the tools, the installer.
</p>

<p align="center">
  <a href="https://github.com/HAKORADev/wish/releases/latest">
    <img src="https://img.shields.io/badge/Release-v0.5.0-green?style=for-the-badge" alt="Release"/>
  </a>
  <a href="https://github.com/HAKORADev/wish/blob/main/LICENSE">
    <img src="https://img.shields.io/badge/License-MIT-blue?style=for-the-badge" alt="MIT"/>
  </a>
  <img src="https://img.shields.io/badge/C-23-teal?style=for-the-badge" alt="C23"/>
</p>

---

**Jump to:** [What it is](#what-it-is) · [Install](#install) · [Quick start](#quick-start) · [Inside one exe](#inside-one-exe) · [The tools](#the-tools) · [Build from source](#build-from-source) · [Scope](#scope)

## What it is

wish is a shell for Windows that speaks the bash grammar you already type: pipes, `&&`/`||`,
redirections (including `2>&1` and heredocs), `if`/`for`/`while`/`until`/`case`, brace groups,
functions with `local`, arrays with slices, `$(( ))` arithmetic and `$( )` command
substitution. The prompt has real line editing — history, cursor keys, Ctrl+C done right —
and the input line is syntax-highlighted the Linux way: keywords magenta, strings green,
variables yellow, operators red, comments grey.

The grammar is pinned by a differential battery in CI: every case in `tests/diff/cases/`
runs through real bash and through wish, and stdout plus the exit code must match. Scripts
written for bash mostly just run; where they do not, the scope section says so in plain
words.

## Install

Download [`wish-install.exe`](https://github.com/HAKORADev/wish/releases/latest) — that one
file carries the whole shell inside it — and run it. It needs one UAC prompt and puts
everything in `Program Files\wish`:

- `wish.exe` — the shell and the tools, one exe
- `uninstal.exe` — a copy of the installer that removes; `uninstal.data` lists everything it
  touches, and its PATH edit removes the single wish folder entry
- `%APPDATA%\wish\wishrc` — your startup script (aliases, options; the prompt hides
  user@host unless you set `PROMPT_SHOW_USER=1` in it)

The installer also adds the folder to PATH, associates `.sh` with wish, pins a Start Menu
shortcut and registers an Apps entry. Without elevation it falls back to
`%LOCALAPPDATA%\Programs\wish` and touches only user scope.

## Quick start

```text
C:\> wish
$ echo hello | tr h H
Hello
$ a=(one two three)
$ echo "${a[@]:1:2}"
two three
$ for s in "A B" "C"; do case "$s" in "A B") echo AB;; *) echo other;; esac; done
AB
other
$ false && { echo yes; } || echo no
no
$ find . -name '*.txt' | sort | head -n 3
$ exit
```

Run a script the bash way — `wish script.sh arg1 arg2` — or double-click a `.sh` file; the
installer already taught Explorer to open it with wish.

## Inside one exe

The terminal is the exe. The classic tools are not a second binary: they compile into
wish.exe and dispatch in-process the moment a command is not a builtin, and a piped stage
re-enters the same exe with `--wu` so pipes and redirections stay exact. `wish --wu ls -la`
runs an applet from any other shell. There is no runtime to install and nothing to activate;
`HOME` is seeded from your profile, so `cd` with no argument and `~` mean your home folder.

## The tools

40 applets ride inside the exe, one C file each under `src/tools/`:

```text
basename cat cp cut date df dirname du echo env false find grep head ln ls mkdir mv nl printf
pwd readlink realpath rm rmdir sed seq sleep sort stat tac tail tee touch tr true uniq wc
which xargs yes
```

`sed` speaks `s/…/…/` with `&`, `\0` and the `\1..\9` capture refs; `find` is GNU's expression
tree (`!` `-a` `-o` `( )`, `-print`/`-delete` in evaluation order); `grep` speaks classes,
`-E` alternation with leftmost-longest matching, `-w`, `-o`. Each applet's honest subset is
printed by `wish --wu` with no arguments.

## Build from source

```bash
git clone https://github.com/HAKORADev/wish.git
cd wish
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # the two unit suites
tests/diff/run.sh                            # the differential battery vs bash
```

Plain C23 — gcc, clang and MSVC all compile it. The only dependency is the C runtime.

## Scope

wish aims at the comfortable middle of bash, and the battery holds it there. What it does
not do yet, in plain words:

- all variables are exported (no shell-only variables; `local` gives function-scoped shadows)
- IFS is fixed to space/tab/newline; arrays are 0-based, dense with unset holes
- no `trap`, `getopts`, job tables, `[[ =~ ]]` or process substitution yet
- functions cannot run inside pipelines on Windows (no fork there); brace groups can, via
  the `--exec-script` child
- `sed`'s pattern side has no `\N` backreferences; the replacement side speaks them

The changelog records every change as it lands, the same way the code moves.
