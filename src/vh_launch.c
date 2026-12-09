/* RecompLauncher command line and data folder -- see vh_launch.h. */
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vh_launch.h"

/* Searched for by the harness (runner.ISOLATION_MARKER) before it launches a
 * build: only builds carrying it honour RECOMP_PARTITION_ROOT. Bump the
 * version if that contract changes. */
const char vh_isolation_marker[] = "GabrielRecomp-isolated-roots-v1";

/* Room the toolkit appends under the save root (UDATA\<title id>\<save>\<file>,
 * it refuses roots longer than MAX_PATH - 96) plus our own "\saves\partitions". */
#define VH_DATA_MAX (MAX_PATH - 96 - 20)

static int fail(char *err, size_t n, const char *msg, const wchar_t *what)
{
    if (what)
        _snprintf_s(err, n, _TRUNCATE, "%s: %ls", msg, what);
    else
        _snprintf_s(err, n, _TRUNCATE, "%s", msg);
    return -1;
}

/* C:\x or \\server\share\x. Not C:x (drive-relative) nor \x (root of the
 * current drive): both depend on the process state the launcher does not own. */
static int is_absolute(const wchar_t *p)
{
    if (p[0] == L'\\' && p[1] == L'\\' && p[2] && p[2] != L'\\')
        return 1;
    return ((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z'))
        && p[1] == L':' && p[2] == L'\\';
}

/* Copies src to dst (n wide chars) with '/' turned into '\' and trailing
 * separators dropped, then validates. O(len). */
static int take_path(const wchar_t *src, wchar_t *dst, size_t n, size_t max_len,
                     const char *opt, char *err, size_t errn)
{
    size_t len = wcslen(src), i;
    if (len == 0)
        return fail(err, errn, opt, L"(empty)");
    if (len >= n || len > max_len) {
        _snprintf_s(err, errn, _TRUNCATE, "%s: path too long", opt);
        return -1;
    }
    for (i = 0; i <= len; i++)
        dst[i] = src[i] == L'/' ? L'\\' : src[i];
    while (len > 3 && dst[len - 1] == L'\\')
        dst[--len] = 0;
    if (!is_absolute(dst)) {
        _snprintf_s(err, errn, _TRUNCATE, "%s must be an absolute path: %ls", opt, src);
        return -1;
    }
    /* No . or .. components: the folder must be the one the launcher named. */
    for (i = 0; i < len; i++) {
        if (dst[i] == L'\\' && dst[i + 1] == L'.'
            && (dst[i + 2] == L'\\' || dst[i + 2] == 0
                || (dst[i + 2] == L'.' && (dst[i + 3] == L'\\' || dst[i + 3] == 0)))) {
            _snprintf_s(err, errn, _TRUNCATE, "%s must not contain . or .. : %ls", opt, src);
            return -1;
        }
    }
    return 0;
}

/* Value of --opt=value or --opt value; NULL when argv[*i] is not this option. */
static const wchar_t *opt_value(int argc, wchar_t **argv, int *i, const wchar_t *name, int *missing)
{
    size_t n = wcslen(name);
    const wchar_t *a = argv[*i];

    *missing = 0;
    if (wcsncmp(a, name, n) != 0)
        return NULL;
    if (a[n] == L'=')
        return a + n + 1;
    if (a[n] != 0)
        return NULL;
    if (*i + 1 >= argc) {
        *missing = 1;
        return NULL;
    }
    return argv[++*i];
}

int vh_parse_args(int argc, wchar_t **argv, VhArgs *out, char *err, size_t errn)
{
    int i, missing;
    const wchar_t *v;

    memset(out, 0, sizeof *out);
    if (errn)
        err[0] = 0;
    for (i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--prepare") == 0) {
            out->prepare = 1;
        } else if ((v = opt_value(argc, argv, &i, L"--game", &missing)) != NULL || missing) {
            if (missing)
                return fail(err, errn, "--game needs a value", NULL);
            if (out->has_game)
                return fail(err, errn, "--game given twice", NULL);
            if (take_path(v, out->game, VH_LAUNCH_PATH_MAX, MAX_PATH - 32, "--game", err, errn))
                return -1;
            out->has_game = 1;
        } else if ((v = opt_value(argc, argv, &i, L"--data", &missing)) != NULL || missing) {
            if (missing)
                return fail(err, errn, "--data needs a value", NULL);
            if (out->has_data)
                return fail(err, errn, "--data given twice", NULL);
            if (take_path(v, out->data, VH_LAUNCH_PATH_MAX, VH_DATA_MAX, "--data", err, errn))
                return -1;
            out->has_data = 1;
        } else {
            return fail(err, errn, "unknown argument", argv[i]);
        }
    }
    /* A game folder without a data folder would put saves and logs back in
     * the shared defaults, which launcher mode exists to avoid. */
    if ((out->has_game || out->prepare) && !out->has_data)
        return fail(err, errn, "--game/--prepare need --data", NULL);
    /* The setup step may leave --game out: with keeps_copy, RecompLauncher leaves it out
     * once the player's copy is gone, and the step then builds from <data>\game. Play
     * always names its game, so --data alone is still refused. */
    if (out->has_data && !out->has_game && !out->prepare)
        return fail(err, errn, "--data needs --game", NULL);
    return 0;
}

int vh_check_partition_root_env(char *err, size_t errn)
{
    const char *p = getenv("RECOMP_PARTITION_ROOT");
    wchar_t w[VH_LAUNCH_PATH_MAX], tmp[VH_LAUNCH_PATH_MAX];

    if (!p)
        return 0;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, w, VH_LAUNCH_PATH_MAX))
        return fail(err, errn, "RECOMP_PARTITION_ROOT is not valid UTF-8 or too long", NULL);
    return take_path(w, tmp, VH_LAUNCH_PATH_MAX, MAX_PATH - 32, "RECOMP_PARTITION_ROOT", err, errn);
}

static int make_dir(const wchar_t *p, char *err, size_t errn)
{
    int r = SHCreateDirectoryExW(NULL, p, NULL);
    DWORD a;

    if (r != ERROR_SUCCESS && r != ERROR_ALREADY_EXISTS && r != ERROR_FILE_EXISTS) {
        _snprintf_s(err, errn, _TRUNCATE, "cannot create %ls (error %d)", p, r);
        return -1;
    }
    a = GetFileAttributesW(p);
    /* A reparse point would send the writes somewhere else. */
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        _snprintf_s(err, errn, _TRUNCATE, "not a plain folder: %ls", p);
        return -1;
    }
    return 0;
}

static int set_env_utf8(const char *name, const wchar_t *value, char *err, size_t errn)
{
    char u[VH_LAUNCH_PATH_MAX * 4];

    if (!WideCharToMultiByte(CP_UTF8, 0, value, -1, u, sizeof u, NULL, NULL)
        || _putenv_s(name, u) != 0) {
        _snprintf_s(err, errn, _TRUNCATE, "cannot set %s", name);
        return -1;
    }
    return 0;
}

int vh_setup_data_dir(const VhArgs *a, char *err, size_t errn)
{
    wchar_t saves[VH_LAUNCH_PATH_MAX], parts[VH_LAUNCH_PATH_MAX], logs[VH_LAUNCH_PATH_MAX];

    if (!a->has_data)
        return fail(err, errn, "no --data", NULL);
    _snwprintf_s(saves, VH_LAUNCH_PATH_MAX, _TRUNCATE, L"%s\\saves", a->data);
    _snwprintf_s(parts, VH_LAUNCH_PATH_MAX, _TRUNCATE, L"%s\\saves\\partitions", a->data);
    _snwprintf_s(logs, VH_LAUNCH_PATH_MAX, _TRUNCATE, L"%s\\logs", a->data);
    if (make_dir(a->data, err, errn) || make_dir(saves, err, errn)
        || make_dir(parts, err, errn) || make_dir(logs, err, errn))
        return -1;
    if (set_env_utf8("RECOMP_SAVE_DIR", saves, err, errn)
        || set_env_utf8("RECOMP_PARTITION_ROOT", parts, err, errn))
        return -1;
    if (!SetCurrentDirectoryW(logs))
        return fail(err, errn, "cannot enter the logs folder", logs);
    return 0;
}
