/* wu_main.c — the in-process applet dispatcher. The multi-call wtools.exe is gone: the
 * applets compile into wish.exe and wish_main calls wu_run_applet(name, argc, argv) for
 * `wish --wu <applet> args...`. name == NULL prints the honest applet summary; a
 * basename with an .exe-style tail still resolves (the old busybox argv[0] habit). */
#include "wu.h"
#include "wu_applets.h"

static int usage(int rc) {
    fputs(
        "the wtools applets - the file and text tools inside wish.exe (POSIX-flavoured, not\n"
        "GNU; dispatched in-process, no separate exe; wave 5)\n"
        "\n"
        "usage:  wish --wu <applet> [args...]   run an applet in-process\n"
        "\n"
        "applets: basename cat cp cut date df dirname du echo env false find grep head ln\n"
        "         ls mkdir mv nl printf pwd readlink realpath rm rmdir sed seq sleep sort\n"
        "         stat tac tail tee touch tr true uniq wc which xargs yes\n"
        "\n"
        "notes:  grep speaks a regex subset (literal . * ^ $ [class] \\esc; -E adds |\n"
        "        + ? {m,n} and ( ) groups with nesting and {m,n} on a group — no\n"
        "        backreferences; an unmatched ) stays literal like GNU; -F is plain\n"
        "        text; -w matches whole words; -o prints each match on its own line —\n"
        "        with -E the matching is leftmost-longest like GNU, so -o 'a|ab' on\n"
        "        \"ab\" prints \"ab\").\n"
        "        sed speaks s/d/p/q with line, $, /re/ and N,M addresses, ! negates an\n"
        "        address; -E/-r switch the regexes to the same group engine; the\n"
        "        replacement speaks & , \\0 (the whole match) and the r34 \\1..\\9 capture\n"
        "        refs (BRE \\(..\\) and -E (..) groups alike; an unset group expands\n"
        "        empty; a \\N past the group count is GNU's invalid-reference error) —\n"
        "        pattern-side \\N backrefs stay out of the engine. -i[SUFFIX] rewrites operands\n"
        "        in place (temp file + rename in the same directory; -i.bak keeps a\n"
        "        backup; line numbers restart per file; an unreadable operand is exit 2,\n"
        "        no operands at all is exit 4). find is GNU's expression tree since r33\n"
        "        (! -a -o and parentheses with GNU precedence, -maxdepth anywhere,\n"
        "        -print/-delete fire in order and gate what follows; -delete walks\n"
        "        depth-first). df/du report byte sizes, not blocks. date's +FORMAT knows %Y %m\n"
        "        %d %H %M %S %T %F %%. sort speaks -r -n -u -f -h -k N -t C (fields split\n"
        "        on one separator, keys run to the end of the line like GNU's) and\n"
        "        permutes flags and operands like GNU. uniq -c -d -u -i -f N -s N -w N.\n"
        "        seq speaks -w and -s (no -f formats). cut's -b/-c are\n"
        "        byte-based; -d C -f LIST -s. tr speaks literals, a-z ranges and \\escapes\n"
        "        with -d -s -c; no [:class:], no [c*n]. stat's -c knows %n %s %F %a %y %Y\n"
        "        (%a approximates from the readonly flag). nl speaks -b a|t|n -w -s -v -i\n"
        "        -n ln|rn|rz. env prints or runs a command with -i -u NAME NAME=VALUE.\n"
        "        which searches PATH, -a lists every match. ln -s falls back to a\n"
        "        directory junction on stock Windows when the symlink privilege is\n"
        , rc ? stderr : stdout);
    return rc;
}

int wu_run_applet(const char *name, int argc, char **argv) {
    if (!name) {
        usage(0); /* no applet asked for: the honest summary, success */
        return 0;
    }
    int id = wu_applet_id(name);
    if (id < 0) id = wu_applet_id_of_arg0(name); /* "ls.exe" / "C:\bin\LS.EXE" still resolve */
    if (id < 0) {
        fprintf(stderr, "wish: --wu: unknown applet '%s'\n", name);
        return usage(2);
    }
    switch (id) {
        case 0: return wu_basename(argc, argv);
        case 1: return wu_cat(argc, argv);
        case 2: return wu_cp(argc, argv);
        case 3: return wu_cut(argc, argv);
        case 4: return wu_date(argc, argv);
        case 5: return wu_df(argc, argv);
        case 6: return wu_dirname(argc, argv);
        case 7: return wu_du(argc, argv);
        case 8: return wu_echo(argc, argv);
        case 9: return wu_env(argc, argv);
        case 10: return wu_false(argc, argv);
        case 11: return wu_find(argc, argv);
        case 12: return wu_grep(argc, argv);
        case 13: return wu_head(argc, argv);
        case 14: return wu_ln(argc, argv);
        case 15: return wu_ls(argc, argv);
        case 16: return wu_mkdir(argc, argv);
        case 17: return wu_mv(argc, argv);
        case 18: return wu_nl(argc, argv);
        case 19: return wu_pwd(argc, argv);
        case 20: return wu_rm(argc, argv);
        case 21: return wu_rmdir(argc, argv);
        case 22: return wu_sed(argc, argv);
        case 23: return wu_seq(argc, argv);
        case 24: return wu_sleep(argc, argv);
        case 25: return wu_sort(argc, argv);
        case 26: return wu_stat(argc, argv);
        case 27: return wu_tail(argc, argv);
        case 28: return wu_tee(argc, argv);
        case 29: return wu_touch(argc, argv);
        case 30: return wu_tr(argc, argv);
        case 31: return wu_true(argc, argv);
        case 32: return wu_uniq(argc, argv);
        case 33: return wu_wc(argc, argv);
        case 34: return wu_which(argc, argv);
        case 35: return wu_yes(argc, argv);
        case 36: return wu_readlink(argc, argv);
        case 37: return wu_realpath(argc, argv);
        case 38: return wu_tac(argc, argv);
        case 39: return wu_xargs(argc, argv);
        case 40: return wu_printf(argc, argv);
    }
    return 2;
}
