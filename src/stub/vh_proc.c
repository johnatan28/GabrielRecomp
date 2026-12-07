#include <windows.h>
#include <string.h>
#include <wchar.h>
#include "vh_proc.h"

int vh_append_arg(wchar_t *cmd, size_t n, const wchar_t *arg)
{
    size_t len = wcslen(cmd);
    const wchar_t *p;

    if (len && len + 1 < n)
        cmd[len++] = L' ';
    if (len + 1 >= n)
        return -1;
    cmd[len++] = L'"';
    for (p = arg;; p++) {
        size_t bs = 0;
        while (*p == L'\\') {
            p++;
            bs++;
        }
        if (*p == 0)
            bs *= 2;                       /* before the closing quote */
        else if (*p == L'"')
            bs = bs * 2 + 1;               /* before an escaped quote */
        if (len + bs + 2 >= n)
            return -1;
        while (bs--)
            cmd[len++] = L'\\';
        if (*p == 0)
            break;
        cmd[len++] = *p;
    }
    cmd[len++] = L'"';
    cmd[len] = 0;
    return 0;
}

int vh_prepare_cmd(wchar_t *app, wchar_t *cmd, size_t n, const wchar_t *dir, const wchar_t *game,
                   const wchar_t *data)
{
    wchar_t runtime[MAX_PATH * 2], script[MAX_PATH * 2], opt[MAX_PATH * 2 + 16];

    if (_snwprintf_s(runtime, MAX_PATH * 2, _TRUNCATE, L"%s\\runtime", dir) < 0
        || _snwprintf_s(app, MAX_PATH * 2, _TRUNCATE, L"%s\\python\\python.exe", runtime) < 0
        || _snwprintf_s(script, MAX_PATH * 2, _TRUNCATE, L"%s\\prepare\\prepare.py", runtime) < 0
        || _snwprintf_s(opt, MAX_PATH * 2 + 16, _TRUNCATE, L"--game=%s", game) < 0)
        return -1;
    cmd[0] = 0;
    if (vh_append_arg(cmd, n, app) || vh_append_arg(cmd, n, L"-X") || vh_append_arg(cmd, n, L"utf8")
        || vh_append_arg(cmd, n, script))
        return -1;
    if (!data && vh_append_arg(cmd, n, L"--check"))
        return -1;
    if (vh_append_arg(cmd, n, opt))
        return -1;
    if (data && (vh_append_arg(cmd, n, L"--data") || vh_append_arg(cmd, n, data)))
        return -1;
    return (vh_append_arg(cmd, n, L"--runtime") || vh_append_arg(cmd, n, runtime)) ? -1 : 0;
}

int vh_child_start(VhChild *c, const wchar_t *app, wchar_t *cmd, int quiet, int piped)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE wr = NULL, nul = NULL;
    BOOL ok;

    memset(c, 0, sizeof *c);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    if (piped) {
        if (!CreatePipe(&c->out, &wr, &sa, 0))
            return -1;
        SetHandleInformation(c->out, HANDLE_FLAG_INHERIT, 0);
        nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
        si.hStdInput = nul;
        si.hStdOutput = wr;
        si.hStdError = wr;
    } else {
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    }
    c->job = CreateJobObjectW(NULL, NULL);
    if (c->job) {
        memset(&lim, 0, sizeof lim);
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(c->job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    }
    ok = CreateProcessW(app, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED | (quiet ? CREATE_NO_WINDOW : 0),
                        NULL, NULL, &si, &pi);
    if (wr)
        CloseHandle(wr);                   /* the child holds the only write end now */
    if (nul && nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok) {
        if (c->out) CloseHandle(c->out);
        if (c->job) CloseHandle(c->job);
        memset(c, 0, sizeof *c);
        return -1;
    }
    if (c->job)
        AssignProcessToJobObject(c->job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    c->process = pi.hProcess;
    return 0;
}

int vh_child_finish(VhChild *c)
{
    DWORD code = (DWORD)-1;

    if (!c->process)
        return -1;
    WaitForSingleObject(c->process, INFINITE);
    GetExitCodeProcess(c->process, &code);
    CloseHandle(c->process);
    if (c->out)
        CloseHandle(c->out);
    if (c->job)
        CloseHandle(c->job);
    memset(c, 0, sizeof *c);
    return (int)code;
}
