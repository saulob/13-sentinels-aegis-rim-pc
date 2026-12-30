/* The Portuguese (Brazil) translation's side of the loader, launcher/localization. */
#ifndef TSR_PTBR_H
#define TSR_PTBR_H

#include <stdint.h>

struct TextWatchList;

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*TsrReadObserver)(const char *guest, uint64_t offset, uint64_t size);

/* The language of the port's own in-game menus and messages, from the text language setting. */
void tsr_ui_language_start(const char *settings_file);
/* After tsr_mods_start: gives `set_observer` a reader's observer when this session logs what is read; nothing otherwise. */
void tsr_ptbr_watch(void (*set_observer)(TsrReadObserver observe));
/* What src/text_watch.h fills, NULL when this session has no log; then whether it does. */
const struct TextWatchList *tsr_ptbr_texts(void);
void tsr_ptbr_texts_watched(int watched);
/* The session's "PTBR SUMMARY", when there is one. */
void tsr_ptbr_report(void);

#ifdef __cplusplus
}
#endif
#endif
