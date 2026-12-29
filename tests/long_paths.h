/* Files at paths longer than the C runtime may take, for a test written in C. Paths are UTF-8. */
#ifndef TSR_TESTS_LONG_PATHS_H
#define TSR_TESTS_LONG_PATHS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Whether this program's ordinary calls take more than 259 characters: Windows has a setting for it. */
int long_paths_work(void);
int long_path_exists(const char *path);
/* The folder with everything in it, to a folder that may not be there yet. */
int long_path_copy(const char *from, const char *to);
int long_path_same(const char *one, const char *other);
int long_path_remove(const char *path);

#ifdef __cplusplus
}
#endif

#endif
