/* uninstaller.c — the wish removal logic (native C, Win32, no dependencies).
 *
 * It is the same binary as the installer: a copy of wish-install.exe named uninstall.exe
 * dispatches here (the exe name decides). It lives in the install directory beside
 * uninstall.data (the manifest the installer wrote) and removes exactly what the manifest
 * lists — the Start Menu shortcut, the .sh association (only when the keys still point at
 * wish), the wish folder's PATH entry (surgically: the one wish folder line, never a
 * snapshot — newer PATH edits survive), the Uninstall registry entry and, on request,
 * the wishrc — then hands the folder itself to a detached cleanup script: a running exe
 * cannot delete itself, so the script waits for this process to exit and takes the whole
 * folder (uninstall.exe included) away with retries.
 *
 * Command line: uninstall.exe [0|1] [--quiet]
 *   1  also removes %APPDATA%\wish\wishrc (the default, 0 or absent, KEEPS it: the user
 *      may have edited theirs and would rather not lose it)
 *   --quiet  console-silent automation mode: no messages and no completion pop-up
 *
 * Exit codes: 0 ok, 1 failed (the message says what).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

typedef struct Entry {
    char kind[32];
    char value[32768];
    struct Entry *next;
} Entry;

static Entry *g_head = NULL;
static int g_quiet = 0;
static int g_purge_wishrc = 0; /* the 1 argument: remove the wishrc too (default keeps it) */
static int g_popup = 1;        /* the completion pop-up; --quiet suppresses it */

static void say(const char *msg, const char *what) {
    if (g_quiet) return;
    printf("uninstall: %s%s%s\n", msg, what ? ": " : "", what ? what : "");
}

static void die(const char *msg, const char *what) {
    fprintf(stderr, "uninstall: %s%s%s\n", msg, what ? ": " : "", what ? what : "");
    exit(1);
}

static void path_join(char *out, size_t n, const char *dir, const char *name) {
    _snprintf(out, n, "%s\\%s", dir, name);
    out[n - 1] = 0;
}

/* reads uninstall.data beside the exe: "kind<TAB>value" lines */
static void read_manifest(const char *dir) {
    char path[MAX_PATH], self[MAX_PATH];
    if (!GetModuleFileNameA(NULL, self, sizeof self)) die("cannot locate uninstall.exe", NULL);
    (void)dir;
    char basedir[MAX_PATH];
    const char *slash = strrchr(self, '\\');
    if (slash && (size_t)(slash - self) < sizeof basedir) {
        memcpy(basedir, self, (size_t)(slash - self));
        basedir[slash - self] = 0;
    } else {
        strcpy(basedir, ".");
    }
    path_join(path, sizeof path, basedir, "uninstall.data");
    FILE *f = fopen(path, "r");
    if (!f) die("uninstall.data is missing (run the uninstaller from the install folder)", path);
    char line[32768 + 64];
    Entry **tail = &g_head;
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        Entry *e = (Entry *)calloc(1, sizeof(Entry));
        if (!e) die("out of memory", NULL);
        _snprintf(e->kind, sizeof e->kind, "%s", line);
        _snprintf(e->value, sizeof e->value, "%s", tab + 1);
        *tail = e;
        tail = &e->next;
    }
    fclose(f);
}

static const char *first_of(const char *kind) {
    for (Entry *e = g_head; e; e = e->next)
        if (!strcmp(e->kind, kind)) return e->value;
    return NULL;
}

static void broadcast_env_change(void) {
    LRESULT _ignored;
    SendMessageTimeoutA(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        (LPARAM) "Environment", SMTO_ABORTIFHUNG, 2000, &_ignored);
    (void)_ignored;
}

/* drops our folder from the PATH value (user-scoped first, then system when listed).
 * Surgical by design: the surviving PATH is today's value minus the one wish line —
 * anything the user added since the install keeps working. */
static void unset_path(const char *dir, int systempath) {
    size_t dl = strlen(dir);
    HKEY roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    const char *keys[2] = { "Environment",
        "SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment" };
    int nroots = systempath ? 2 : 1;
    for (int i = 0; i < nroots; i++) {
        HKEY k;
        if (RegOpenKeyExA(roots[i], keys[i], 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &k)
            != ERROR_SUCCESS) continue;
        char cur[32768] = "";
        DWORD type = 0, size = sizeof cur;
        RegQueryValueExA(k, "Path", NULL, &type, (BYTE *)cur, &size);
        char next[32768] = "";
        size_t o = 0;
        char *p = cur;
        while (*p) {
            char *semi = strchr(p, ';');
            size_t len = semi ? (size_t)(semi - p) : strlen(p);
            if (!(len == dl && _strnicmp(p, dir, dl) == 0) && len > 0) {
                if (o && o < sizeof next - 1) next[o++] = ';';
                if (len >= sizeof next - o) len = sizeof next - o - 1;
                memcpy(next + o, p, len);
                o += len;
                next[o] = 0;
            }
            if (!semi) break;
            p = semi + 1;
        }
        RegSetValueExA(k, "Path", 0, type == REG_EXPAND_SZ ? REG_EXPAND_SZ : REG_SZ,
                       (const BYTE *)next, (DWORD)(strlen(next) + 1));
        RegCloseKey(k);
    }
    broadcast_env_change();
}

/* deletes the association only when the keys still point at wish (never at another shell) */
static void unset_association(void) {
    char cmd[32768];
    DWORD size = sizeof cmd, type = 0;
    HKEY k;
    int ours = 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Classes\\wish.script\\shell\\open\\command",
                      0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, NULL, NULL, &type, (BYTE *)cmd, &size) == ERROR_SUCCESS
            && type == REG_SZ) ours = 1;
        RegCloseKey(k);
    }
    if (!ours) return;
    const char *found = first_of("assoccmd");
    if (found && strcmp(found, cmd)) return; /* someone re-registered it: leave it */
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\Classes\\wish.script");
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\Classes\\.sh");
    say("association .sh removed", NULL);
}

/* the folder cleanup a running exe cannot do itself: a detached cmd script waits for the
 * uninstaller to exit, then takes the whole folder (uninstall.exe included) away, with
 * retries so a just-closed wish window's handle has time to die. */
static void spawn_folder_cleanup(const char *dir) {
    char temp[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, temp)) return;
    char script[MAX_PATH];
    path_join(script, sizeof script, temp, "wish-uninstall.cmd");
    FILE *f = fopen(script, "w");
    if (!f) return;
    fprintf(f,
        "@echo off\r\n"
        "rem wish uninstall cleanup: waits for the uninstaller, then removes the folder\r\n"
        "ping -n 3 127.0.0.1 > NUL\r\n"
        "set /a WISH_TRIES=0\r\n"
        ":retry\r\n"
        "rd /s /q \"%s\" > NUL 2>&1\r\n"
        "if not exist \"%s\\uninstall.exe\" goto done\r\n"
        "set /a WISH_TRIES+=1\r\n"
        "if %%WISH_TRIES%% geq 100 goto done\r\n"
        "ping -n 2 127.0.0.1 > NUL\r\n"
        "goto retry\r\n"
        ":done\r\n"
        "del /f /q \"%s\" > NUL 2>&1\r\n",
        dir, dir, script);
    fclose(f);
    char cmdline[MAX_PATH * 3];
    _snprintf(cmdline, sizeof cmdline, "cmd /c \"%s\"", script);
    cmdline[sizeof cmdline - 1] = 0;
    wchar_t *w = (wchar_t *)malloc((strlen(cmdline) + 1) * sizeof(wchar_t));
    if (!w) return;
    MultiByteToWideChar(CP_UTF8, 0, cmdline, -1, w, (int)(strlen(cmdline) + 1));
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    ZeroMemory(&pi, sizeof pi);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (CreateProcessW(NULL, w, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess); /* the script outlives us on purpose */
    }
    free(w);
}

int uninstall_main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--quiet")) { g_quiet = 1; g_popup = 0; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("wish uninstall - removes everything the installer wrote (see uninstall.data)");
            puts("usage: uninstall [0|1] [--quiet]");
            puts("  1  also removes the wishrc; the default (0) keeps it");
            return 0;
        }
        else if (!strcmp(argv[i], "1")) g_purge_wishrc = 1;
        else if (!strcmp(argv[i], "0")) g_purge_wishrc = 0;
    }

    read_manifest(NULL);
    const char *dir = first_of("install");
    if (!dir) die("the manifest has no install line", NULL);
    int systempath = 0;
    const char *sp = first_of("systempath");
    if (sp && !strcmp(sp, "1")) systempath = 1;

    for (Entry *e = g_head; e; e = e->next) {
        if (!strcmp(e->kind, "file")) {
            if (DeleteFileA(e->value)) say("removed", e->value);
        } else if (!strcmp(e->kind, "shortcut")) {
            if (DeleteFileA(e->value)) say("removed", e->value);
        } else if (!strcmp(e->kind, "wishrc")) {
            /* the user's startup script: kept unless the 1 argument said otherwise —
             * it may carry months of their own aliases and PATH lines */
            if (g_purge_wishrc) {
                if (DeleteFileA(e->value)) say("wishrc removed", e->value);
                char wdir[MAX_PATH];
                const char *slash = strrchr(e->value, '\\');
                if (slash) {
                    size_t n = (size_t)(slash - e->value);
                    memcpy(wdir, e->value, n);
                    wdir[n] = 0;
                    RemoveDirectoryA(wdir); /* gone when empty; a user's files stay */
                }
            } else {
                say("wishrc kept", e->value);
            }
        } else if (!strcmp(e->kind, "regkey")) {
            RegDeleteTreeA(HKEY_CURRENT_USER, e->value);
            say("uninstall entry removed", e->value);
        }
    }
    unset_association();
    unset_path(dir, systempath);
    say("PATH entry removed", dir);

    /* the manifest goes too (the folder cleanup would take it anyway; deleting here keeps
     * a half-removed install re-runnable if the folder stays because wish.exe is running) */
    char mp[MAX_PATH];
    path_join(mp, sizeof mp, dir, "uninstall.data");
    DeleteFileA(mp);

    /* the folder itself: the detached script waits for this process to exit and takes
     * uninstall.exe and the rest away, retries included */
    spawn_folder_cleanup(dir);

    int clean = 1;
    {
        DWORD a = GetFileAttributesA(dir);
        if (a == INVALID_FILE_ATTRIBUTES) clean = 1;
        else if (a & FILE_ATTRIBUTE_DIRECTORY) clean = 0; /* wish.exe or another file still held */
    }
    if (clean) say("folder removed", dir);
    else say("folder left to the cleanup script (a file is still in use)", dir);

    if (g_popup) {
        char msg[1024];
        if (clean) {
            _snprintf(msg, sizeof msg,
                      "wish was uninstalled.\n\n"
                      "The install folder was removed and its PATH entry is gone.\n"
                      "Open a NEW terminal so the old PATH is not inherited.\n\n"
                      "Your wishrc was %s (%%APPDATA%%\\wish\\wishrc).",
                      g_purge_wishrc ? "removed" : "kept");
        } else {
            _snprintf(msg, sizeof msg,
                      "wish was uninstalled.\n\n"
                      "One or more files were still in use (a wish window may be open),\n"
                      "so the folder clears itself the moment they close.\n"
                      "Close any open wish windows and open a NEW terminal afterwards.\n\n"
                      "Your wishrc was %s (%%APPDATA%%\\wish\\wishrc).",
                      g_purge_wishrc ? "removed" : "kept");
        }
        msg[sizeof msg - 1] = 0;
        wchar_t *wmsg = (wchar_t *)malloc((strlen(msg) + 1) * sizeof(wchar_t));
        wchar_t *wtitle = (wchar_t *)malloc(16 * sizeof(wchar_t));
        if (wmsg && wtitle) {
            MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, (int)(strlen(msg) + 1));
            MultiByteToWideChar(CP_UTF8, 0, "wish uninstall", -1, wtitle, 15);
            wtitle[15] = 0;
            MessageBoxW(NULL, wmsg, wtitle, MB_OK | MB_ICONINFORMATION);
        }
        free(wmsg);
        free(wtitle);
    } else if (!g_quiet) {
        puts("wish removed. a NEW terminal drops the old PATH.");
    }
    return 0;
}
