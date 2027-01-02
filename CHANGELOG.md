# wish changelog

wish moves in small honest steps: every change is written down here while it is made, so
the record and the code cannot drift apart. The newest release is on top.

## 0.5.0 — the first release

The opening release of wish: one exe that is the terminal and the tools, the one-file
installer, and the CI that keeps the grammar honest against real bash.

### the shell

- a bash-flavoured REPL in pure C23: pipes, `&&`/`||`/`;`, quoting, globs, heredocs,
  `if`/`elif`/`else`, `for`/`while`/`until`, `case`, brace groups `{ …; }` (as plain
  commands, in `&&`/`||` chains and as pipeline stages), `[[ ]]`, functions with `local`,
  subshells, `$( )`/backtick command substitution, `$(( ))` arithmetic, redirections
  (`< > >> 2> 2>&1`, `/dev/null` mapped to the Windows bit-bucket), background `&`,
  `set -e`, `alias`/`unalias`
- variables: `${v:-w}`, `${v:=w}`, `${v:+w}`, `${v?msg}` with bash's abort semantics, `${#v}`,
  the `#`/`%` pattern trims, tilde expansion, `export`, `unset`, `declare`/`typeset` with
  `-a -i -r -x -p`
- arrays: `arr=(a b c)`, `arr+=(x y)`, arithmetic subscripts, holes, `${arr[@]:o:l}` slices
  with negative offsets, `${@:o:l}` positional slices where offset 0 is `$0`
- hard expansion errors abort the command with bash's rc 1 (the whole line, the way bash
  does); `?` ends a non-interactive script — probed command-by-command against real GNU
  bash 5.2 with live diffs
- a real line editor at the prompt: history, cursor keys, Home/End/Delete, Ctrl+C drops the
  line like bash, Ctrl+D exits, Ctrl+L redraws — and the input is syntax-highlighted the
  Linux way (keywords, strings, variables, operators, comments)
- the prompt shows the working directory; `PROMPT_SHOW_USER=1` in the wishrc puts
  user@host in front. `HOME` is seeded from the profile, so bare `cd`, `~` and `$HOME` mean
  the home folder
- the wishrc lives in `%APPDATA%\wish\wishrc` (the Unix-style `~/.wishrc` works too);
  `wish script.sh args`, `wish -c 'line'`, `--cwd`, `--version`

### the tools — inside the exe, one C file per tool

- 40 applets compile into wish.exe and dispatch in-process; a piped stage re-enters the
  same exe with `--wu`, so `ls | sort | head` keeps exact pipes and redirections. There is
  no wtools.exe and no second payload file
- file ops: `ls cp mv rm mkdir rmdir touch ln stat basename dirname realpath readlink`
- text: `grep sed sort uniq cut tr head tail nl tac wc tee seq printf echo`
- system: `find df du env which pwd sleep date true false xargs yes`
- `grep` — classes, `-E` alternation with GNU's leftmost-longest rule, `-w` `-o` `-F`
- `sed` — `s/…/…/[g][i]`, addresses, `-i[SUFFIX]`, `&`/`\0`/`\1..\9` replacement refs with
  GNU's invalid-reference refusal
- `find` — GNU's expression tree: `!` `-a` `-o` `( )`, actions fire in evaluation order,
  `-maxdepth` anywhere, `-delete` depth-first
- `sort -h`, `du -sh`, `df -h`, `head -n`, `wc -l` and friends behave like the GNU flags
  scripts actually use

### the installer

- `wish-install.exe` — the one download: the exe carries wish.exe inside it (a "WSI1"
  trailer with size and crc32) and installs into `Program Files\wish` (UAC-elevated; a
  `%LOCALAPPDATA%` fallback without). It writes the embedded wishrc, adds the folder to
  PATH, associates `.sh`, pins the Start Menu shortcut and registers the Apps entry
- `uninstal.exe` — the same binary, copied into the install folder under its uninstall
  name; `uninstal.data` lists everything it touches and the removal is exact: files,
  shortcut, association (only while the keys still point at wish), the single wish PATH
  entry, the registry entry, then its own file at reboot
- the release asset list is exactly one file: `wish-install.exe`

### keeping it honest

- two unit suites build separately and never ship inside the exe: the tools' 285 checks and
  the shell's 177 checks
- the differential battery (`tests/diff/cases/`): every case runs through real bash and
  through wish on the CI, stdout and the exit code must match — quoting, brace groups,
  `case` with `&` in patterns, `for` lists, `${@:o:l}` slices, `2>/dev/null` through a
  pipe, functions, the whole report one-liner that found the first parser gaps
