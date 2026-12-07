/* RecompLauncher command line and data folder.
 *
 *   GabrielRecomp.exe                                   original behaviour
 *   GabrielRecomp.exe --game=<folder> --data <folder>   launcher mode
 *
 * In launcher mode every host write the runtime makes is kept under <data>:
 * saves (UDATA/TDATA/cache) in <data>\saves, partition images in
 * <data>\saves\partitions, and the working directory -- where the kernel log
 * and the stderr log go -- is <data>\logs. */
#ifndef VH_LAUNCH_H
#define VH_LAUNCH_H

#include <stddef.h>
#include <wchar.h>

#define VH_LAUNCH_PATH_MAX 260

extern const char vh_isolation_marker[];

typedef struct {
    int has_game, has_data, prepare;
    wchar_t game[VH_LAUNCH_PATH_MAX];   /* absolute, backslashes, no trailing separator */
    wchar_t data[VH_LAUNCH_PATH_MAX];
} VhArgs;

/* 0 on success; otherwise a one-line reason in err. Pure: no I/O. */
int vh_parse_args(int argc, wchar_t **argv, VhArgs *out, char *err, size_t errn);

/* RECOMP_PARTITION_ROOT, when set, must be an absolute path: an unusable value
 * must stop the launch, never fall back to the shared default folder. */
int vh_check_partition_root_env(char *err, size_t errn);

/* Creates <data>\{saves,saves\partitions,logs}, points RECOMP_SAVE_DIR and
 * RECOMP_PARTITION_ROOT at them (UTF-8, as the toolkit reads them) and makes
 * <data>\logs the working directory. */
int vh_setup_data_dir(const VhArgs *a, char *err, size_t errn);

#endif
