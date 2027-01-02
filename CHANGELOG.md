# wish changelog

wish moves in small honest steps: every change is written down here while it is made, so
the record and the code cannot drift apart. The newest release is on top.

## 0.5.0 — the first release

The opening release of wish: one exe that is the terminal and the tools, the one-file
installer, and the CI that keeps the grammar honest against real bash. Re-cut in place
after the first install testing: the fixes below are part of this same 0.5.0 tag.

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
- the prompt shows `user@host:~$` like a Linux box (the example prompt in every shell
  tutorial); `PROMPT_QUIET=1` in the wishrc brings the bare working directory back. `HOME`
  is seeded from the profile, so bare `cd`, `~` and `$HOME` mean the home folder
- the wishrc lives in `%APPDATA%\wish\wishrc` (the Unix-style `~/.wishrc` works too);
  `wish script.sh args`, `wish -c 'line'`, `--cwd`, `--version`

### what the first install testing fixed (the same 0.5.0 tag, re-cut in place)

- **the prompt accepted no typing** — the line editor read the console key events through
  the wrong half of the `uChar` union, so every plain keystroke looked like a control
  character and was swallowed (Enter and Backspace were the only keys that worked). One
  read of `UnicodeChar` fixes it; the highlighter's VT escapes now go to stderr's console
  handle too, so the colours show in every terminal
- **`alias`/`unalias` are real now** (the shipped wishrc used them; the shell answered
  "alias: command not found" three times at startup): bash's textual first-word
  substitution — the value re-parses at use time, `type` reports aliases, and an alias in
  a pipeline or under a redirection rides the same `--exec-script` child as a brace group
- **`history`** — the numbered listing (the editor kept the entries; nothing printed them)
- **`getopts`** — the bash loop over `$@` or explicit words, `OPTIND`/`OPTARG` semantics
  and both silent and loud error forms probed byte-for-byte against bash 5.2 (including
  the stale-OPTARG rule and silent mode setting the NAME to the offending letter)
- **`${v/pat/rep}`** — `/` first match, `//` every match, `/#` start-anchored, `/%`
  end-anchored, glob patterns, literal replacement, delete when the replacement is missing
- **functions run in pipelines and under redirections on Windows** — the stage re-enters
  this exe as `--exec-script` with the whole function table serialized ahead of the call,
  so a function that calls another one resolves; the old "functions cannot run in
  pipelines" error is gone
- **the applets always win over PATH** (the busybox rule): the battery's `printf | sort`
  never reached our sort at all — CreateProcess resolved `System32\sort.exe`, which reads
  pipes as UTF-16 under CP 65001 and prints `??`; native `find.exe` shadowed ours the same
  way. Applet-named stages now re-enter wish directly, and the pinned "sort pipe read"
  gap turned out to be exactly this
- **`du` speaks GNU disk usage**: bytes on disk (st_blocks on POSIX, the cluster-rounded
  size on Windows), 1K units, `-h` shaped like coreutils ("4.0K" under ten, "20K" past it)
  — the shared human formatter was fixed for `df -h`/`ls -h` too; files print only when
  they are the operand, like GNU
- **`true`/`false` are builtins like bash's** — the compound executor seeds every `&&`/`||`
  tail after a construct with a `true`/`false` stub, and with the applet-first rule that
  stub would have spawned a child per connector; as builtins the tails stay in-process,
  and the first CI run of this tag caught exactly that (plus a missing separator in the
  re-entry line, `--wumkdir` — one space, nine red cases)
- the REPL never asked the old `PROMPT_SHOW_USER`; the wishrc template was rewritten for
  the new default prompt and the working aliases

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
- `uninstall.exe` — the same binary, copied into the install folder under its uninstall
  name; `uninstall.data` lists everything it touches and the removal is exact: files,
  shortcut, association (only while the keys still point at wish), the single wish PATH
  entry (surgical: PATH lines added after the install survive), the registry entry. The
  folder itself is taken by a detached cleanup script that waits for the uninstaller to
  exit — a running exe cannot delete itself — with retries, so `uninstall.exe` and the
  folder go away even though the exe was running; `uninstall.exe 1` also removes the
  wishrc, the default (0) keeps a user's edits. Both installer and uninstaller show a
  small completion pop-up on an interactive run (installed/updated, where it landed, type
  `wish`; uninstalled, what was kept); `--quiet` stays console-silent for automation
- the release asset list is exactly one file: `wish-install.exe`

### keeping it honest

- two unit suites build separately and never ship inside the exe: the tools' 285 checks and
  the shell's 177 checks
- the differential battery (`tests/diff/cases/`): every case runs through real bash and
  through wish on the CI, stdout and the exit code must match — quoting, brace groups,
  `case` with `&` in patterns, `for` lists, `${@:o:l}` slices, `2>/dev/null` through a
  pipe, functions, `du -sh`'s disk-usage numbers, the whole report one-liner that found
  the first parser gaps. On the Linux CI the battery is green across the board; the
  windows-known-diffs list holds only the du cases' filesystem nuance, each with its reason
