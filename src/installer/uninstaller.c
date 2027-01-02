/* uninstaller.c — the wish removal logic (native C, Win32, no dependencies).
 *
 * It is the same binary as the installer: a copy of wish-install.exe named uninstal.exe
 * dispatches here (the exe name decides). It lives in the install directory beside
 * uninstal.data (the manifest the installer wrote) and removes exactly what the manifest
 * lists — the executables, the Start Menu shortcut, the .sh association (only when the
 * keys still point at wish), the wish folder's PATH entry, the wishrc and the Uninstall
 * registry entry — then schedules its own file for deletion at reboot (a running exe
 * cannot delete itself) and removes the install directory when it ends up empty.
 *
 * Exit codes: 0 ok (a --quiet removal is silent), 1 failed (the message says what).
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

/* reads uninstal.data beside the exe: "kind<TAB>value" lines */
static void read_manifest(const char *dir) {
    char path[MAX_PATH], self[MAX_PATH];
    if (!GetModuleFileNameA(NULL, self, sizeof self)) die("cannot locate uninstal.exe", NULL);
    (void)dir;
    char basedir[MAX_PATH];
    const char *slash = strrchr(self, '\\');
    if (slash && (size_t)(slash - self) < sizeof basedir) {
        memcpy(basedir, self, (size_t)(slash - self));
        basedir[slash - self] = 0;
    } else {
        strcpy(basedir, ".");
    }
    path_join(path, sizeof path, basedir, "uninstal.data");
    FILE *f = fopen(path, "r");
    if (!f) die("uninstal.data is missing (run the uninstaller from the install folder)", path);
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

static LONG reg_set(HKEY root, const char *key, const char *name, const char *value) {
    HKEY k;
    LONG rc = RegCreateKeyExA(root, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)(strlen(value) + 1));
    RegCloseKey(k);
    return rc;
}

static void broadcast_env_change(void) {
    LRESULT _ignored;
    SendMessageTimeoutA(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        (LPARAM) "Environment", SMTO_ABORTIFHUNG, 2000, &_ignored);
    (void)_ignored;
}

/* drops our folder from the PATH value (user-scoped first, then system when listed) */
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
        RegSetValueExA(k, "Path", 0, REG_EXPAND_SZ, (const BYTE *)next, (DWORD)(strlen(next) + 1));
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

int uninstall_main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--quiet")) g_quiet = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("wish uninstall - removes everything the installer wrote (see uninstal.data)");
            puts("usage: uninstal [--quiet]");
            return 0;
        }
    }

    read_manifest(NULL);
    const char *dir = first_of("install");
    if (!dir) die("the manifest has no install line", NULL);
    int systempath = 0;
    const char *sp = first_of("systempath");
    if (sp && !strcmp(sp, "1")) systempath = 1;

    /* the executables and the manifest itself; the exe schedules its own deletion */
    for (Entry *e = g_head; e; e = e->next) {
        if (!strcmp(e->kind, "file")) {
            if (DeleteFileA(e->value)) say("removed", e->value);
        } else if (!strcmp(e->kind, "shortcut")) {
            if (DeleteFileA(e->value)) say("removed", e->value);
        } else if (!strcmp(e->kind, "wishrc")) {
            if (DeleteFileA(e->value)) say("removed", e->value);
            char wdir[MAX_PATH];
            const char *slash = strrchr(e->value, '\\');
            if (slash) {
                size_t n = (size_t)(slash - e->value);
                memcpy(wdir, e->value, n);
                wdir[n] = 0;
                RemoveDirectoryA(wdir); /* gone when empty; a user's files stay */
            }
        } else if (!strcmp(e->kind, "regkey")) {
            RegDeleteTreeA(HKEY_CURRENT_USER, e->value);
            say("uninstall entry removed", e->value);
        }
    }
    unset_association();
    unset_path(dir, systempath);
    say("PATH entry removed", dir);

    /* self-delete: a running exe cannot remove itself, Windows can do it at reboot */
    char self[MAX_PATH];
    if (GetModuleFileNameA(NULL, self, sizeof self))
        MoveFileExA(self, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    /* the manifest last, so a failed run can be retried */
    char mp[MAX_PATH];
    path_join(mp, sizeof mp, dir, "uninstal.data");
    DeleteFileA(mp);
    if (!RemoveDirectoryA(dir)) say("folder kept (not empty)", dir);
    else say("folder removed", dir);
    if (!g_quiet) puts("wish removed. a NEW terminal drops the old PATH.");
    return 0;
}
