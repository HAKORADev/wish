/* installer.c — wish-install.exe, the one download (native C, Win32, no dependencies).
 *
 * ONE binary does everything. The release ships it alone: the built wish.exe rides inside
 * it, appended behind the installer's own code with a "WSI1" trailer (size + crc32), so
 * double-clicking the download installs the whole thing. With the embedded
 * requireAdministrator manifest it elevates, then:
 *   1. writes wish.exe (from the embedded payload, or from beside the exe in a dev build)
 *      and a copy of itself as uninstall.exe into the install directory
 *      (C:\Program Files\wish by default, --dir overrides),
 *   2. writes %APPDATA%\wish\wishrc when there is none (the startup script, embedded here),
 *   3. appends the install directory to the system PATH,
 *   4. associates .sh with wish under HKCU\Software\Classes (open + icon),
 *   5. pins a Start Menu shortcut,
 *   6. registers an Uninstall entry so Settings > Apps knows wish,
 *   7. writes uninstall.data — the manifest the uninstaller reads back.
 * The uninstaller is the same binary: a copy named uninstall.exe dispatches to the removal
 * logic, which removes exactly the manifest's list — its PATH edit drops the one wish
 * folder entry, not a snapshot of the whole PATH, so PATH edits made after the install
 * survive. When it finishes (and when the uninstaller finishes) an interactive run shows
 * a small completion pop-up; --quiet stays console-silent for automation.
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
static char g_self[MAX_PATH];      /* where wish-install.exe lives     */
static char g_selfpath[MAX_PATH];  /* its full path (for the self-copy) */
static char g_shortcut[MAX_PATH];  /* the Start Menu .lnk              */
static char g_wishrc[MAX_PATH];    /* %APPDATA%\wish\wishrc            */
static int  g_hklm = 0;            /* system PATH when elevated        */

/* ------------------------------------------------------- embedded payload --- */

static unsigned char *g_payload = NULL;   /* the wish.exe bytes inside this exe */
static long long g_payload_len = 0;

static unsigned long crc32_of(const unsigned char *p, long long n) {
    static unsigned long table[256];
    static int ready = 0;
    if (!ready) {
        for (unsigned long i = 0; i < 256; i++) {
            unsigned long c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320UL ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    unsigned long crc = 0xFFFFFFFFUL;
    for (long long i = 0; i < n; i++) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFUL;
}

/* the trailer sits in the last 24 bytes: "WSI1" | u64 size | u32 crc32 | u32 pad */
static void load_embedded(void) {
    HANDLE f = CreateFileA(g_selfpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart < 48) { CloseHandle(f); return; }
    LARGE_INTEGER off; off.QuadPart = sz.QuadPart - 24;
    if (!SetFilePointerEx(f, off, NULL, FILE_BEGIN)) { CloseHandle(f); return; }
    unsigned char tail[24];
    DWORD got = 0;
    if (!ReadFile(f, tail, 24, &got, NULL) || got != 24 || memcmp(tail, "WSI1", 4)) { CloseHandle(f); return; }
    long long plen;
    memcpy(&plen, tail + 4, 8);
    unsigned long crc;
    memcpy(&crc, tail + 12, 4);
    if (plen <= 0 || plen > sz.QuadPart - 48 || plen > (64LL << 20)) { CloseHandle(f); return; }
    unsigned char *buf = (unsigned char *)malloc((size_t)plen);
    if (!buf) { CloseHandle(f); return; }
    off.QuadPart = sz.QuadPart - 24 - plen;
    if (!SetFilePointerEx(f, off, NULL, FILE_BEGIN) ||
        !ReadFile(f, buf, (DWORD)plen, &got, NULL) || got != (DWORD)plen) {
        free(buf); CloseHandle(f); return;
    }
    CloseHandle(f);
    if (crc32_of(buf, plen) != crc) { free(buf); return; } /* a truncated download: fall back */
    if (plen < 2 || buf[0] != 'M' || buf[1] != 'Z') { free(buf); return; } /* not an exe */
    g_payload = buf;
    g_payload_len = plen;
}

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

/* the uninstaller is the same binary; the exe name dispatches (uninstaller.c) */
int uninstall_main(int argc, char **argv);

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

/* the startup script written once (a missing or user-edited file is never overwritten);
 * the prompt is user@host:~$ by default now — PROMPT_QUIET=1 brings the bare folder back */
static const char *WISHRC_TEXT =
    "# wishrc - wish reads this file once at startup, before the first prompt.\n"
    "# It is a plain wish script: anything you can type at the prompt works here.\n"
    "\n"
    "# a couple of aliases worth keeping (wish speaks alias/unalias now)\n"
    "alias ll='ls -l'\n"
    "alias la='ls -la'\n"
    "alias ..='cd ..'\n"
    "\n"
    "# the prompt looks like Linux's by default (user@host:~$); uncomment for the bare folder\n"
    "# PROMPT_QUIET=1\n"
    "\n"
    "# your own tool folders, the bash way:\n"
    "# export PATH=\"$PATH:/c/your/tools\"\n";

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
    path_join(un, sizeof un, g_dir, "uninstall.exe");
    _snprintf(icon, sizeof icon, "%s,0", exe);
    icon[sizeof icon - 1] = 0;
    char quiet[MAX_PATH * 2];
    _snprintf(quiet, sizeof quiet, "\"%s\"", un);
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
    char target[MAX_PATH];
    path_join(target, sizeof target, g_dir, name);
    if (g_payload && !strcmp(name, "wish.exe")) {
        /* the release shape: the exe rides inside this download */
        HANDLE f = CreateFileA(target, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) die("could not write into the install directory", target);
        DWORD wrote = 0;
        WriteFile(f, g_payload, (DWORD)g_payload_len, &wrote, NULL);
        CloseHandle(f);
        if (wrote != (DWORD)g_payload_len) die("short write", target);
    } else {
        /* the dev shape: the files sit beside the installer */
        char src[MAX_PATH];
        path_join(src, sizeof src, g_self, name);
        if (GetFileAttributesA(src) == INVALID_FILE_ATTRIBUTES)
            die("missing payload file (build with the release workflow, or place the exe beside the installer)", name);
        if (!CopyFileA(src, target, FALSE))
            die("could not copy into the install directory", target);
    }
    if (dst) { _snprintf(dst, dn, "%s", target); dst[dn - 1] = 0; }
    manifest("file", target);
}

int main(int argc, char **argv) {
    if (!GetModuleFileNameA(NULL, g_selfpath, sizeof g_selfpath)) die("cannot locate the installer", NULL);
    /* one binary, two jobs: a copy named uninstall.exe removes, everything else installs */
    {
        const char *b = strrchr(g_selfpath, '\\');
        b = b ? b + 1 : g_selfpath;
        if (_strnicmp(b, "uninstall", 9) == 0) return uninstall_main(argc, argv);
    }
    _snprintf(g_self, sizeof g_self, "%s", g_selfpath);
    g_self[sizeof g_self - 1] = 0;
    dir_of(g_self, g_self, sizeof g_self);
    load_embedded();

    const char *argdir = NULL;
    int quiet = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dir") && i + 1 < argc) argdir = argv[++i];
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) { puts("wish installer " WISH_VERSION); return 0; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("wish installer " WISH_VERSION);
            puts("usage: wish-install [--dir DIR] [--quiet]");
            puts("  installs wish.exe into DIR (default: Program Files\\wish),");
            puts("  writes the wishrc, adds the folder to PATH, associates .sh, and");
            puts("  writes uninstall.data + uninstall.exe (a copy of this exe) for the");
            puts("  clean removal. The exe ships inside this file.");
            return 0;
        } else die("unknown argument", argv[i]);
    }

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
    /* installed vs updated: the pop-up says which one this run was */
    int updating = 0;
    {
        char prev[MAX_PATH];
        path_join(prev, sizeof prev, g_dir, "wish.exe");
        updating = GetFileAttributesA(prev) != INVALID_FILE_ATTRIBUTES;
    }
    CreateDirectoryA(g_dir, NULL);

    /* the manifest lands FIRST: a half-finished run still uninstalls cleanly */
    char manifest_path[MAX_PATH];
    path_join(manifest_path, sizeof manifest_path, g_dir, "uninstall.data");
    g_manifest = fopen(manifest_path, "w");
    if (!g_manifest) die("cannot write the manifest", manifest_path);
    manifest("install", g_dir);
    manifest("version", WISH_VERSION);
    manifest("systempath", g_hklm ? "1" : "0");

    copy_payload("wish.exe", NULL, 0);
    /* the uninstaller is this exe itself, copied under its uninstall name */
    {
        char target[MAX_PATH];
        path_join(target, sizeof target, g_dir, "uninstall.exe");
        if (!CopyFileA(g_selfpath, target, FALSE))
            die("could not copy the uninstaller into the install directory", target);
        manifest("file", target);
    }

    write_wishrc();
    set_path();
    CoInitialize(NULL);
    make_shortcut(g_dir);
    set_association();
    register_uninstall();
    fclose(g_manifest);
    g_manifest = NULL;
    CoUninitialize();

    if (!quiet) {
        printf("  wish.exe, uninstall.exe            copied\n");
        printf("  PATH                                 %s\n", g_hklm ? "(system, appended)" : "(user, appended)");
        printf("  .sh                                  opens with wish\n");
        printf("  wishrc                               %s\n", g_wishrc[0] ? g_wishrc : "(left as is)");
        printf("installed. open a NEW terminal and type wish.\n");
        printf("uninstall: \"Settings > Apps\" or %s\\uninstall.exe\n", g_dir);
    }
    if (!quiet) {
        /* the completion pop-up the download double-click deserves: where wish landed
         * and what to type to start it (updated runs say so too) */
        char msg[1024];
        _snprintf(msg, sizeof msg,
                  "wish %s %s.\n\n"
                  "Installed to:  %s\n"
                  "The folder is on the PATH and .sh files open with wish.\n\n"
                  "Open a NEW terminal and type:  wish",
                  WISH_VERSION, updating ? "was updated" : "is installed", g_dir);
        msg[sizeof msg - 1] = 0;
        wchar_t *wmsg = (wchar_t *)malloc((strlen(msg) + 1) * sizeof(wchar_t));
        wchar_t *wtitle = (wchar_t *)malloc(32 * sizeof(wchar_t));
        if (wmsg && wtitle) {
            MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, (int)(strlen(msg) + 1));
            MultiByteToWideChar(CP_UTF8, 0, "wish installer", -1, wtitle, 31);
            wtitle[31] = 0;
            MessageBoxW(NULL, wmsg, wtitle, MB_OK | MB_ICONINFORMATION);
        }
        free(wmsg);
        free(wtitle);
    }
    return 0;
}
