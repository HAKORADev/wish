/* installer.c — the wish setup binary (native C, Win32, no dependencies).
 *
 * Run it from the extracted release folder (it sits beside wish.exe, wtools.exe and
 * uninstal.exe). With the embedded requireAdministrator manifest it elevates, then:
 *   1. copies wish.exe + wtools.exe + uninstal.exe into the install directory
 *      (C:\Program Files\wish by default, --dir overrides),
 *   2. writes %APPDATA%\wish\wishrc when there is none (the startup script),
 *   3. appends the install directory to the system PATH (the old value is recorded),
 *   4. associates .sh with wish under HKCU\Software\Classes (open + icon),
 *   5. pins a Start Menu shortcut,
 *   6. registers an Uninstall entry so Settings > Apps knows wish,
 *   7. writes uninstal.data — the manifest the uninstaller reads back.
 * Everything the installer touches is written down in uninstal.data; the uninstaller
 * removes exactly that list and nothing else.
 *
 * Exit codes: 0 ok, 1 failed (the message says what and why).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#define WISH_VERSION "0.5.0"

static char g_dir[MAX_PATH];       /* the install directory            */
static char g_self[MAX_PATH];      /* where setup.exe lives            */
static char g_shortcut[MAX_PATH];  /* the Start Menu .lnk              */
static char g_wishrc[MAX_PATH];    /* %APPDATA%\wish\wishrc            */
static char g_oldpath[32768];      /* PATH before we touched it        */
static int  g_hklm = 0;            /* system PATH when elevated        */

/* ---------------------------------------------------------------- helpers --- */

static void die(const char *msg, const char *what) {
    fprintf(stderr, "setup: %s%s%s\n", msg, what ? ": " : "", what ? what : "");
    exit(1);
}

static void dir_of(const char *path, char *out, size_t n) {
    const char *slash = strrchr(path, '\\');
    if (!slash) slash = strrchr(path, '/');
    if (slash && (size_t)(slash - path) < n) {
        memcpy(out, path, (size_t)(slash - path));
        out[slash - path] = 0;
    } else {
        _snprintf(out, n, ".");
        out[n - 1] = 0;
    }
}

static void path_join(char *out, size_t n, const char *dir, const char *name) {
    _snprintf(out, n, "%s\\%s", dir, name);
    out[n - 1] = 0;
}

static BOOL is_admin(void) {
    BOOL r = FALSE;
    PSID group = NULL;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &group)) {
        CheckTokenMembership(NULL, group, &r);
        FreeSid(group);
    }
    return r;
}

/* one manifest line, appended */
static FILE *g_manifest = NULL;
static void manifest(const char *kind, const char *value) {
    if (g_manifest) fprintf(g_manifest, "%s\t%s\n", kind, value);
}

static LONG reg_set(HKEY root, const char *key, const char *name, const char *value) {
    HKEY k;
    LONG rc = RegCreateKeyExA(root, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)(strlen(value) + 1));
    RegCloseKey(k);
    return rc;
}

static LONG reg_get(HKEY root, const char *key, const char *name, char *out, DWORD n) {
    HKEY k;
    LONG rc = RegOpenKeyExA(root, key, 0, KEY_QUERY_VALUE, &k);
    if (rc != ERROR_SUCCESS) return rc;
    DWORD type = 0, size = n;
    rc = RegQueryValueExA(k, name, NULL, &type, (BYTE *)out, &size);
    RegCloseKey(k);
    if (rc == ERROR_SUCCESS && type != REG_SZ && type != REG_EXPAND_SZ) rc = ERROR_INVALID_DATA;
    return rc;
}

static void broadcast_env_change(void) {
    LRESULT _ignored;
    SendMessageTimeoutA(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        (LPARAM) "Environment", SMTO_ABORTIFHUNG, 2000, &_ignored);
    (void)_ignored;
}

/* the Start Menu shortcut via IShellLink (COM does the .lnk binary) */
static void make_shortcut(const char *dir) {
    char programs[MAX_PATH];
    if (g_hklm) {
        if (SHGetSpecialFolderPathA(NULL, programs, CSIDL_COMMON_PROGRAMS, FALSE) == FALSE)
            SHGetSpecialFolderPathA(NULL, programs, CSIDL_PROGRAMS, FALSE);
    } else {
        SHGetSpecialFolderPathA(NULL, programs, CSIDL_PROGRAMS, FALSE);
    }
    path_join(g_shortcut, sizeof g_shortcut, programs, "wish.lnk");

    IShellLinkA *link = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IShellLinkA, (void **)&link);
    if (hr != S_OK || !link) return;
    char target[MAX_PATH];
    path_join(target, sizeof target, dir, "wish.exe");
    link->lpVtbl->SetPath(link, target);
    link->lpVtbl->SetDescription(link, "wish — a bash-flavoured shell for Windows");
    link->lpVtbl->SetWorkingDirectory(link, dir);
    IPersistFile *pf = NULL;
    if (link->lpVtbl->QueryInterface(link, &IID_IPersistFile, (void **)&pf) == S_OK && pf) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, g_shortcut, -1, wpath, MAX_PATH);
        pf->lpVtbl->Save(pf, wpath, TRUE);
        pf->lpVtbl->Release(pf);
        manifest("shortcut", g_shortcut);
    }
    link->lpVtbl->Release(link);
}

/* the startup script written once (a missing or user-edited file is never overwritten) */
static const char *WISHRC_TEXT =
    "# wishrc - wish reads this file once at startup, before the first prompt.\n"
    "# It is a plain wish script: anything you can type at the prompt works here.\n"
    "\n"
    "# a couple of aliases worth keeping\n"
    "alias ll='ls -l'\n"
    "alias la='ls -la'\n"
    "alias ..='cd ..'\n";

static void write_wishrc(void) {
    char appdata[MAX_PATH];
    if (!GetEnvironmentVariableA("APPDATA", appdata, sizeof appdata)) return;
    char wishdir[MAX_PATH];
    path_join(wishdir, sizeof wishdir, appdata, "wish");
    CreateDirectoryA(wishdir, NULL);
    path_join(g_wishrc, sizeof g_wishrc, wishdir, "wishrc");
    if (GetFileAttributesA(g_wishrc) != INVALID_FILE_ATTRIBUTES) return; /* keep the user's */
    HANDLE f = CreateFileA(g_wishrc, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(f, WISHRC_TEXT, (DWORD)strlen(WISHRC_TEXT), &wrote, NULL);
    CloseHandle(f);
    manifest("wishrc", g_wishrc);
}

/* PATH: append the install dir, remembering the untouched value for the manifest */
static void set_path(void) {
    HKEY root = g_hklm ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    const char *envkey = g_hklm
        ? "SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"
        : "Environment";
    char cur[32768];
    LONG rc = reg_get(root, envkey, "Path", cur, sizeof cur);
    if (rc != ERROR_SUCCESS) cur[0] = 0;
    _snprintf(g_oldpath, sizeof g_oldpath, "%s", cur);
    g_oldpath[sizeof g_oldpath - 1] = 0;

    /* already present? a case-insensitive substring scan with separator checks */
    const char *p = cur;
    size_t dl = strlen(g_dir);
    while (*p) {
        if (_strnicmp(p, g_dir, dl) == 0 && (p[dl] == ';' || p[dl] == 0) &&
            (p == cur || p[-1] == ';')) {
            return; /* already on PATH */
        }
        const char *semi = strchr(p, ';');
        if (!semi) break;
        p = semi + 1;
    }
    char next[32768];
    if (cur[0]) _snprintf(next, sizeof next, "%s;%s", cur, g_dir);
    else        _snprintf(next, sizeof next, "%s", g_dir);
    next[sizeof next - 1] = 0;
    if (reg_set(root, envkey, "Path", next) != ERROR_SUCCESS)
        die("could not write the PATH value", envkey);
    broadcast_env_change();
}

static void set_association(void) {
    char cmd[MAX_PATH * 2], icon[MAX_PATH], exe[MAX_PATH];
    path_join(exe, sizeof exe, g_dir, "wish.exe");
    _snprintf(cmd, sizeof cmd, "\"%s\" \"%%1\" %%*", exe);
    cmd[sizeof cmd - 1] = 0;
    _snprintf(icon, sizeof icon, "%s,0", exe);
    icon[sizeof icon - 1] = 0;
    if (reg_set(HKEY_CURRENT_USER, "Software\\Classes\\.sh", NULL, "wish.script") != ERROR_SUCCESS)
        die("could not associate .sh (HKCU\\Software\\Classes\\.sh)", NULL);
    reg_set(HKEY_CURRENT_USER, "Software\\Classes\\wish.script", NULL, "wish script");
    reg_set(HKEY_CURRENT_USER, "Software\\Classes\\wish.script\\DefaultIcon", NULL, icon);
    reg_set(HKEY_CURRENT_USER, "Software\\Classes\\wish.script\\shell\\open\\command",
            NULL, cmd);
    /* a shell-open verb for right-click convenience */
    reg_set(HKEY_CURRENT_USER, "Software\\Classes\\wish.script\\shell\\openwith\\command",
            NULL, cmd);
    reg_set(HKEY_CURRENT_USER, "Software\\Classes\\wish.script\\shell\\openwith",
            "MuiVerb", "Open with wish");
    /* record: the uninstaller removes the keys only when they still point at us */
    manifest("assoc", ".sh=wish.script");
    manifest("assoccmd", cmd);
}

static void register_uninstall(void) {
    char key[256], exe[MAX_PATH], icon[MAX_PATH], un[MAX_PATH];
    _snprintf(key, sizeof key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\wish");
    path_join(exe, sizeof exe, g_dir, "wish.exe");
    path_join(un, sizeof un, g_dir, "uninstal.exe");
    _snprintf(icon, sizeof icon, "%s,0", exe);
    icon[sizeof icon - 1] = 0;
    char quiet[MAX_PATH * 2];
    _snprintf(quiet, sizeof quiet, "\"%s\" --quiet", un);
    quiet[sizeof quiet - 1] = 0;
    reg_set(HKEY_CURRENT_USER, key, "DisplayName", "wish (a bash-flavoured shell for Windows)");
    reg_set(HKEY_CURRENT_USER, key, "DisplayVersion", WISH_VERSION);
    reg_set(HKEY_CURRENT_USER, key, "Publisher", "HAKORADev");
    reg_set(HKEY_CURRENT_USER, key, "DisplayIcon", icon);
    reg_set(HKEY_CURRENT_USER, key, "UninstallString", quiet);
    reg_set(HKEY_CURRENT_USER, key, "NoModify", "1");
    reg_set(HKEY_CURRENT_USER, key, "NoRepair", "1");
    manifest("regkey", key);
}

static void copy_payload(const char *name, char *dst, size_t dn) {
    char src[MAX_PATH];
    path_join(src, sizeof src, g_self, name);
    char target[MAX_PATH];
    path_join(target, sizeof target, g_dir, name);
    if (GetFileAttributesA(src) == INVALID_FILE_ATTRIBUTES)
        die("missing payload file (run setup.exe from the extracted release folder)", name);
    if (!CopyFileA(src, target, FALSE))
        die("could not copy into the install directory", target);
    if (dst) { _snprintf(dst, dn, "%s", target); dst[dn - 1] = 0; }
    manifest("file", target);
}

int main(int argc, char **argv) {
    const char *argdir = NULL;
    int quiet = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dir") && i + 1 < argc) argdir = argv[++i];
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) { puts("wish setup " WISH_VERSION); return 0; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("wish setup " WISH_VERSION);
            puts("usage: setup [--dir DIR] [--quiet]");
            puts("  installs wish.exe + wtools.exe into DIR (default: Program Files\\wish),");
            puts("  writes the wishrc, adds the folder to PATH, associates .sh, and");
            puts("  writes uninstal.data + uninstal.exe for the clean removal.");
            return 0;
        } else die("unknown argument", argv[i]);
    }

    if (!GetModuleFileNameA(NULL, g_self, sizeof g_self)) die("cannot locate setup.exe", NULL);
    dir_of(g_self, g_self, sizeof g_self);

    g_hklm = is_admin();
    if (argdir) {
        _snprintf(g_dir, sizeof g_dir, "%s", argdir);
        g_dir[sizeof g_dir - 1] = 0;
        /* strip a trailing backslash for tidy PATH output */
        size_t l = strlen(g_dir);
        while (l > 1 && (g_dir[l - 1] == '\\' || g_dir[l - 1] == '/')) g_dir[--l] = 0;
    } else if (g_hklm) {
        char pf[MAX_PATH];
        if (!SHGetSpecialFolderPathA(NULL, pf, CSIDL_PROGRAM_FILES, FALSE))
            die("cannot resolve Program Files", NULL);
        path_join(g_dir, sizeof g_dir, pf, "wish");
    } else {
        char lad[MAX_PATH];
        if (!SHGetSpecialFolderPathA(NULL, lad, CSIDL_LOCAL_APPDATA, FALSE))
            die("cannot resolve the local app data folder", NULL);
        path_join(g_dir, sizeof g_dir, lad, "Programs\\wish");
    }

    if (!quiet) printf("wish setup %s -> %s\n", WISH_VERSION, g_dir);
    CreateDirectoryA(g_dir, NULL);

    /* the manifest lands FIRST: a half-finished run still uninstalls cleanly */
    char manifest_path[MAX_PATH];
    path_join(manifest_path, sizeof manifest_path, g_dir, "uninstal.data");
    g_manifest = fopen(manifest_path, "w");
    if (!g_manifest) die("cannot write the manifest", manifest_path);
    manifest("install", g_dir);
    manifest("version", WISH_VERSION);
    manifest("systempath", g_hklm ? "1" : "0");

    copy_payload("wish.exe", NULL, 0);
    copy_payload("wtools.exe", NULL, 0);
    copy_payload("uninstal.exe", NULL, 0);

    write_wishrc();
    set_path();
    manifest("oldpath", g_oldpath);
    CoInitialize(NULL);
    make_shortcut(g_dir);
    set_association();
    register_uninstall();
    fclose(g_manifest);
    g_manifest = NULL;
    CoUninitialize();

    if (!quiet) {
        printf("  wish.exe, wtools.exe, uninstal.exe  copied\n");
        printf("  PATH                                 %s\n", g_hklm ? "(system, appended)" : "(user, appended)");
        printf("  .sh                                  opens with wish\n");
        printf("  wishrc                               %s\n", g_wishrc[0] ? g_wishrc : "(left as is)");
        printf("installed. open a NEW terminal and type wish.\n");
        printf("uninstall: \"Settings > Apps\" or %s\\uninstal.exe\n", g_dir);
    }
    return 0;
}
