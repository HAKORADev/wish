#!/usr/bin/env bash
# The differential battery: every case runs through real bash AND through wish, and the
# outputs plus exit codes must match. This is the gate that keeps the grammar honest —
# a parser regression fails here before it can fail a user.
# Windows runners: bash = Git for Windows' bash.exe; wish = the built exe.
set -u
cd "$(dirname "$0")"
WISH="${WISH:-../../build/Release/wish.exe}"
[ -x "$WISH" ] || WISH="${WISH:-../../build/wish}"
command -v cygpath >/dev/null 2>&1 && WISH="$(cygpath -u "$WISH")" # a windows-style env path into a bash-executable one
BASH_BIN="${BASH_BIN:-bash}"
command -v cygpath >/dev/null 2>&1 && [ -n "${BASH_BIN:-}" ] && case "$BASH_BIN" in *[\\]*) BASH_BIN="$(cygpath -u "$BASH_BIN")";; esac
[ -x "$WISH" ] || { echo "wish binary not found at $WISH" >&2; exit 2; }
# the cases exercise wish's OWN applets: on windows the harness's PATH would let
# CreateProcess resolve ls/sort/du to the MSYS exes (their pipe writes convert LF to
# CRLF and poison the comparison), so wish alone runs against a bare windows PATH
CLEANPATH="/c/Windows/System32:/c/Windows"
if [ "${OS:-}" = "Windows_NT" ]; then
    run_wish() { env PATH="$CLEANPATH" "$WISH" "$@"; }
else
    run_wish() { "$WISH" "$@"; }
fi
pass=0; fail=0; failed=()
KNOWN="$PWD/$(dirname "${BASH_SOURCE[0]:-$0}")/windows-known-diffs.txt"
[ -f windows-known-diffs.txt ] && KNOWN="$PWD/windows-known-diffs.txt"
skip_case() { # a case name may be listed with a reason when the gap is windows-only and documented
    [ "${OS:-}" = "Windows_NT" ] || return 1
    grep -qE "^$1[ \t]*-" windows-known-diffs.txt 2>/dev/null
}
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
for case_file in cases/*.sh; do
    base=$(basename "$case_file")
    if skip_case "$base"; then
        echo "SKIP $base (documented windows gap)"
        continue
    fi
    cp "$case_file" "$scratch/case.sh"
    (cd "$scratch" && "$BASH_BIN" case.sh > bash.out 2>bash.err; echo $? > bash.rc)
    (cd "$scratch" && run_wish case.sh > wish.out 2>wish.err; echo $? > wish.rc)
    if diff -q "$scratch/bash.out" "$scratch/wish.out" >/dev/null 2>&1 &&
       diff -q "$scratch/bash.rc" "$scratch/wish.rc" >/dev/null 2>&1; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1)); failed+=("$case_file")
        echo "FAIL $case_file"
        echo "--- stdout diff (< bash, > wish):"
        diff "$scratch/bash.out" "$scratch/wish.out" || true
        echo "--- rc diff:"
        diff "$scratch/bash.rc" "$scratch/wish.rc" || true
        echo "--- wish stderr:"
        cat "$scratch/wish.err" || true
        echo "--- bytes (bash vs wish, first differing lines):"
        if ! diff -q "$scratch/bash.out" "$scratch/wish.out" >/dev/null 2>&1; then
            echo "[bash.out]"; od -c "$scratch/bash.out" | head -6
            echo "[wish.out]"; od -c "$scratch/wish.out" | head -6
        fi
    fi
done
echo "differential: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
