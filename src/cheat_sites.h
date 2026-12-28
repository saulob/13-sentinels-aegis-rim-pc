/* Where the cheats enter the game's code. Every known build has its own places, each found by its offset and by code that
 * must be there exactly once in the image. The places a cheat depends on are changed all together or not at all, and a
 * cheat whose places are not right stays unavailable while the others work. */
#ifndef TSR_CHEAT_SITES_H
#define TSR_CHEAT_SITES_H

#include <stddef.h>
#include <stdint.h>

#include "cheats.h"
#include "code_survey.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CHEAT_SITE_DAMAGE,       /* a hit's damage, about to be taken from the target's HP */
    CHEAT_SITE_EP_SPEND,     /* the unit gets the EP the weapon leaves it with */
    CHEAT_SITE_EP_CHECK,     /* whether the EP is enough for a weapon */
    CHEAT_SITE_WEAPON_WAIT,  /* the unit gets the weapon's wait */
    CHEAT_SITE_BRAIN_LOAD,   /* a pilot's brain load after a battle */
    CHEAT_SITE_EXPERIENCE,   /* a pilot's experience after a battle */
    CHEAT_SITE_CHIPS_PICKUP, /* Meta-Chips of a destroyed enemy */
    CHEAT_SITE_CHIPS_BONUS,  /* Meta-Chips of a battle's result */
    CHEAT_SITE_CHIPS_STORY,  /* Meta-Chips of an event */
    CHEAT_SITE_CHIPS_TOTAL,  /* the Meta-Chips in hand, for a menu */
    CHEAT_SITE_META_USE,     /* a Meta-Skill takes a use */
    CHEAT_SITE_META_GAUGE,   /* a Meta-Skill empties the gauge */
    CHEAT_SITE_META_READY,   /* whether the gauge is full */
    CHEAT_SITE_META_COUNT,   /* the uses left */
    CHEAT_SITE_ACTIVE_UNIT,  /* only read: leads to the unit whose turn it is */
    CHEAT_SITE_TERMINAL,     /* only read: leads to the terminal */
    CHEAT_SITE_COUNT
} CheatSite;

typedef enum { CHEAT_SITES_FOUND, CHEAT_SITES_UNKNOWN_BUILD, CHEAT_SITES_MISMATCH } CheatSitesLocate;

typedef struct {
    uint32_t offset; /* image offset of the replaced instructions, or of the displacement a read-only place holds */
    uint8_t length;
    uint8_t hooked;
    uint8_t right;   /* the build's code is there, and nowhere else */
} CheatSiteFound;

const char *cheat_site_name(CheatSite site);
/* Bit for each CheatSite the cheat needs. */
uint32_t cheat_sites_needed(CheatId id);
int cheat_sites_known(const char *build);
/* The code around a site of the build, as hexadecimal bytes: ?? is any byte, and the site is what stands in [ ]. NULL for an
 * unknown build. */
const char *cheat_site_code(const char *build, CheatSite site);

/* The sites of a build key ("CUSA19610-1.00"). On a mismatch `sites` tells which are right and `why` names the first that is
 * not. */
CheatSitesLocate cheat_sites_locate(const uint8_t *image, uint64_t size, const char *build,
                                    CheatSiteFound sites[CHEAT_SITE_COUNT], char *why, size_t why_size);

/* Looks for the same code in the image of any build. */
void cheat_sites_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey);
/* The same against some of the known builds only. */
void cheat_sites_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey);

size_t cheat_sites_stub_bytes(void);

/* Installs what the build's code allows and makes those cheats available, prints which are not and why, and returns how many
 * are. */
int cheat_sites_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size);

#ifdef __cplusplus
}
#endif

#endif
