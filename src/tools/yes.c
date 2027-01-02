/* yes — the yes applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave2.c. */
#if !defined(_WIN32)
#define _GNU_SOURCE /* execvpe on the POSIX replica side */
#endif
#include "wu.h"
#include "wu_util.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include <winioctl.h> /* FSCTL_SET_REPARSE_POINT / FSCTL_GET_REPARSE_POINT, after windows.h */
#else
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <sys/wait.h>
#include <utime.h>
#endif

int wu_yes(int argc, char **argv) {
    char *word = (char *)"y";
    int own = 0; /* the joined copy is ours to free; the "y" literal is not */
    if (argc > 1) {
        size_t need = 0;
        for (int k = 1; k < argc; k++) need += strlen(argv[k]) + 1;
        char *j = (char *)malloc(need);
        if (!j) wu_die();
        size_t off = 0;
        for (int k = 1; k < argc; k++) {
            if (off) j[off++] = ' ';
            size_t l = strlen(argv[k]);
            memcpy(j + off, argv[k], l);
            off += l;
        }
        j[off] = 0;
        word = j;
        own = 1;
    }
    /* stop honestly when the reader leaves (the write fails), never spin forever */
    for (;;) {
        if (fputs(word, stdout) == EOF || fputc('\n', stdout) == EOF) break;
        if (fflush(stdout) != 0) break;
    }
    if (own) free(word);
    return 0;
}

