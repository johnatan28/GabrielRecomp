/* Standalone probe: links the real kernel_path.c, not the game. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

void xbox_path_init(const char *game_dir, const char *save_dir);
BOOL xbox_translate_path(const char *path, wchar_t *out, DWORD count);
const char *xbox_LookupSymbolicLink(const char *link) { (void)link; return NULL; }
void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }

int main(int argc, char **argv)
{
    wchar_t out[MAX_PATH];
    int i;
    if (argc != 2 || !getenv("RECOMP_PARTITION_ROOT")) return 2;
    xbox_path_init(argv[1], getenv("RECOMP_PARTITION_ROOT"));
    for (i = 0; i <= 5; ++i) {
        char device[64];
        snprintf(device, sizeof(device), "\\Device\\Harddisk0\\Partition%d", i);
        if (!xbox_translate_path(device, out, MAX_PATH)) return 3;
        wprintf(L"%ls\n", out);
    }
    return 0;
}
