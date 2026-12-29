/* The launcher's catalog of supported builds, for a test written in C. */
#ifndef TSR_TESTS_EXIT_GAME_CATALOG_H
#define TSR_TESTS_EXIT_GAME_CATALOG_H

#ifdef __cplusplus
extern "C" {
#endif

enum { CATALOG_BUILDS = 16, CATALOG_EBOOTS = 4, CATALOG_LANGUAGES = 8 };

typedef struct {
    const char *key, *code, *title_id, *app_ver;
    const char *eboots[CATALOG_EBOOTS]; /* SHA-256; NULL ends them */
    const char *languages[CATALOG_LANGUAGES];
    int language_count;
} CatalogBuild;

/* How many the catalog has; at most `most` are written. */
int catalog_builds(CatalogBuild *out, int most);

#ifdef __cplusplus
}
#endif

#endif
