/* The cheats of the launcher's and the in-game Cheats pages: one table, and what each is set to in this run. Everything
 * is Off unless the player turns it on. The launcher's choice comes from tsr.ini; a change made in the game lasts until
 * the game closes and is never written there. */
#ifndef TSR_CHEATS_H
#define TSR_CHEATS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CHEAT_INFINITE_HEALTH,
    CHEAT_INFINITE_EP,
    CHEAT_INFINITE_TERMINAL_HEALTH,
    CHEAT_INSTANT_WEAPON_COOLDOWN,
    CHEAT_DAMAGE_MULTIPLIER,
    CHEAT_ONE_HIT_KILL,
    CHEAT_NO_BRAIN_OVERLOAD,
    CHEAT_EXPERIENCE_MULTIPLIER,
    CHEAT_INFINITE_META_SKILLS,
    CHEAT_META_CHIPS_MULTIPLIER,
    CHEAT_MAX_META_CHIPS,
    CHEAT_COUNT
} CheatId;

typedef enum { CHEAT_COMBAT, CHEAT_PILOTS, CHEAT_RESOURCES, CHEAT_CATEGORY_COUNT } CheatCategory;

typedef enum {
    CHEAT_SWITCH,     /* 0 or 1 */
    CHEAT_MULTIPLIER, /* 0 or the factor */
    CHEAT_ACTION      /* done once when the player confirms it in the game; never stored */
} CheatKind;

typedef struct {
    CheatId id;
    const char *key; /* in tsr.ini; NULL for an action */
    const char *name;
    const char *description;
    CheatCategory category;
    CheatKind kind;
    const int *values; /* ascending from 0, which is Off */
    int value_count;
    int permanent; /* what it gives ends up in the save */
} CheatInfo;

const CheatInfo *cheat_info(CheatId id);
const char *cheat_category_name(CheatCategory category);

/* "Off", "On", "10x". */
const char *cheat_value_name(CheatId id, int value);
/* The value a stored text stands for: Off for a missing one and for anything the cheat does not offer. */
int cheat_parse(CheatId id, const char *text);

/* A new run with the stored values. No cheat is available until the running game's code was verified for it. */
void cheats_start(const int stored[CHEAT_COUNT]);
/* `reason` tells the player why the game cannot have the cheat, NULL makes it available. It must stay valid. */
void cheat_set_unavailable(CheatId id, const char *reason);
const char *cheat_unavailable(CheatId id);

/* What the cheat does now: Off while it is unavailable. Read by the hooks. */
int cheat_value(CheatId id);
/* For this run only. 1 when it changed. */
int cheat_choose(CheatId id, int value);

/* Max Meta-Chips: a confirmed request that the game's own thread takes once, where it reads its Meta-Chips. */
typedef enum {
    MAX_CHIPS_IDLE,
    MAX_CHIPS_WAITING,
    MAX_CHIPS_RUNNING,
    MAX_CHIPS_DONE,
    MAX_CHIPS_ALREADY,
    MAX_CHIPS_REFUSED /* what is there cannot be a number of Meta-Chips */
} MaxChipsState;

MaxChipsState max_chips_state(void);
int max_chips_request(void);
/* Ends a request nobody took; a finished one can be asked for again after it. */
void max_chips_dismiss(void);
int max_chips_claim(void);
void max_chips_finish(MaxChipsState result);

#ifdef __cplusplus
}
#endif

#endif
