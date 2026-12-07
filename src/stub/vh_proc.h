/* Child processes of the release program: command lines, the setup step's
 * Python, and a job that ends every child with this process. */
#ifndef VH_PROC_H
#define VH_PROC_H

#include <windows.h>
#include <wchar.h>

#define VH_CMD_MAX 8192

/* Appends one argument with the quoting CommandLineToArgvW undoes. 0 or -1. */
int vh_append_arg(wchar_t *cmd, size_t n, const wchar_t *arg);

/* The setup step, from the release folder dir:
 *   data != NULL  runtime\python\python.exe -X utf8 runtime\prepare\prepare.py
 *                 --game=<game> --data <data> --runtime <dir>\runtime
 *   data == NULL  the same with --check and no --data (only checks the copy)
 * app gets the python path (MAX_PATH * 2). 0 or -1. */
int vh_prepare_cmd(wchar_t *app, wchar_t *cmd, size_t n, const wchar_t *dir, const wchar_t *game,
                   const wchar_t *data);

typedef struct {
    HANDLE process, job, out;   /* out: read end of stdout+stderr when piped, else NULL */
} VhChild;

/* Starts cmd suspended inside a kill-on-close job, then resumes it. quiet: no
 * console window. piped: stdout and stderr go to c->out; otherwise the
 * child inherits ours. 0 or -1. */
int vh_child_start(VhChild *c, const wchar_t *app, wchar_t *cmd, int quiet, int piped);

/* Waits, closes everything, returns the exit code (or -1). */
int vh_child_finish(VhChild *c);

#endif
