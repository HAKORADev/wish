# wish changelog

wish moves in small honest steps: every change is written down here while it is made, so
the record and the code cannot drift apart. The newest release is on top.

## 0.5.0 — the first release

The opening release of wish: the shell, the tools, the installer and the CI that keeps
them honest.

### the shell

- a bash-flavoured REPL in pure C: pipes, `&&`/`||`/`;`, quoting, globs, heredocs,
  `if`/`elif`/`else`, `for`/`while`/`until`, `case`, `[[ ]]`, functions with `local`,
  subshells, `$( )`/backtick command substitution, `$(( ))` arithmetic, redirections
  (`< > >> 2> 2>&1 <<< <<`), background `&`, `set -e`, `alias`/`unalias`
- variables: `${v:-w}`, `${v:=w}`, `${v:+w}`, `${v?msg}` (with bash's abort semantics —
  the message lands, the command skips with rc 1, a non-interactive script ends), `${#v}`,
  `${v#pat}` `${v##pat}` `${v%pat}` `${v%%pat}`, tilde expansion, `export`, `unset`,
  `declare`/`typeset` with `-a -i -r -x -p`
- arrays: `arr=(a b c)`, `arr+=(x y)`, `arr[i]=v` with arithmetic subscripts, holes,
  `${arr[@]}` `${arr[*]}` `${#arr[@]}` `${arr[N]:-default}`, `${arr[@]:o:l}` slices with
  negative offsets and subscripts, `${@:o:l}` positional slices where offset 0 is `$0`
- hard expansion errors abort the command with bash's rc 1 (and the whole LINE, the way
  bash does), `?` ends a non-interactive script — probed command-by-command against real
  GNU bash 5.2 with live diffs
- `wish script.sh args`, `wish -c 'line'`, `--cwd`, `--norc`-style startup handling via
  the wishrc in `%APPDATA%\wish`, `--version`, honest help

### the tools (wtools.exe, one binary, 40+ applets)

- file ops: `ls cat cp mv rm mkdir rmdir touch ln stat basename dirname realpath readlink`
- text: `grep sed sort uniq cut tr head tail nl tac wc tee seq printf echo`
- system: `find df du env which pwd sleep date true false xargs yes`
- `grep` — classes, `-E` alternation with GNU's leftmost-longest rule, `-w` `-o` `-F`
- `sed` — `s/…/…/[g][i]`, addresses, `-i[SUFFIX]`, `&`/`\0`/`\1..\9` replacement refs with
  GNU's invalid-reference refusal, computed from the engine's recovered capture spans
- `find` — GNU's expression tree: `!` `-a` `-o` `( )`, actions fire in evaluation order,
  `-maxdepth` anywhere, `-delete` depth-first with the silent dot-start skip

### the installer

- `setup.exe` — installs into `Program Files\wish` (UAC-elevated; a `%LOCALAPPDATA%`
  fallback without), adds the folder to PATH, associates `.sh` with wish, writes
  `%APPDATA%\wish\wishrc`, pins a Start Menu shortcut and registers an Apps entry
- `uninstal.data` — the manifest of everything the installer touched
- `uninstal.exe` — removes exactly the manifest list: files, shortcut, association (only
  while the keys still point at wish), the PATH entry, the registry entry, and schedules
  its own deletion
