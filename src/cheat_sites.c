#include "cheat_sites.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cheat_hooks.h"
#include "code_shape.h"
#include "code_signature.h"
#include "guest_hook.h"

/* cheat_site_code: [ ] holds the replaced instructions or the displacement that is read. */
#define CALL "[e8 ?? ?? ?? ??] "
#define CALLED "e8 ?? ?? ?? ?? "
#define CHIPS_LIMIT_IN_RCX "48 b9 f6 e3 0b 54 02 00 00 00 "
#define ADD_CHIPS_TO_RBX "c5 fa 59 05 ?? ?? ?? ?? c4 e1 fa 2c d8 [48 03 98 88 9d 02 00] " CALLED CHIPS_LIMIT_IN_RCX
#define ADD_CHIPS_TO_RCX "48 ba f6 e3 0b 54 02 00 00 00 48 01 c9 [48 03 88 88 9d 02 00] 48 39 d1 "
#define READ_CHIPS \
    "48 89 e5 " CALLED "48 89 c1 48 b8 67 66 66 66 66 66 66 66 [48 f7 a9 88 9d 02 00] 48 89 d0 48 c1 fa 02 48 c1 e8 3f "
#define ADD_BRAIN_LOAD "89 c1 c1 f9 1f c4 e2 70 f2 d8 " CALLED "[42 03 9c 28 a8 78 03 00] "
#define EXPERIENCE_CAP "0f 4c c8 89 c8 c1 f8 1f c4 e2 78 f2 c1 "
#define USE_WEAPON "55 48 89 e5 41 57 41 56 41 55 41 54 53 48 83 ec 68 "
#define USE_WEAPON_EARLIER \
    USE_WEAPON "4c 8b 25 ?? ?? ?? ?? 4c 8d 3d [?? ?? ?? ??] 49 89 fd b9 58 02 00 00 49 8b 04 24 48 89 45 d0 49 8b 07 " \
               "48 85 c0 74 ?? 48 03 88 98 00 00 00 4c 8b 31 41 83 8d "
#define TERMINAL_GAUGE "48 8d 05 [?? ?? ?? ??] 48 8b 00 48 8b 80 "

typedef struct {
    CheatLayout layout;
    CheatRegisters registers;
    const char *code[CHEAT_SITE_COUNT];
} CodeForm;

#define REG(name) offsetof(GuestRegs, name)

#define LAYOUT_EARLIER(health, ep, piloted, enemy) \
    {0x194, health, ep, piloted, enemy, 0x90, 0x1a0, 0x18, 0x98, 0x258, 0x188, 0x18c, 0x29d88}

#define DAMAGE_USA "45 0f 4e ef 4c 8b 7d 80 84 c0 44 0f 45 e9 [45 89 ee 45 89 af bc 00 00 00] 41 8b 94 24 ac 02 00 00"
#define EP_CHECK "[48 8b 07 39 70 4c] 0f 9e c0 c3"
#define WEAPON_WAIT "c5 ea 2a c2 4c 89 f7 " CALL "41 8b 86 bc 02 00 00 41 89 86 c0 02 00 00"
#define BRAIN_LOAD ADD_BRAIN_LOAD "81 fb 10 27 00 00 41 0f 4d de"
#define EXPERIENCE_R12 "3d 40 42 0f 00 " EXPERIENCE_CAP "[44 39 e0 44 0f 4e e0] 44 89 a3 90 03 00 00"
#define EXPERIENCE_RBX "3d 40 42 0f 00 " EXPERIENCE_CAP "[39 d8 0f 4e d8] 41 89 9f 90 03 00 00"
#define CHIPS_PICKUP "c5 fa 59 83 84 01 00 00 c5 fa 59 45 90 " ADD_CHIPS_TO_RBX "48 39 cb"
#define CHIPS_BONUS "c4 c1 7a 59 86 84 01 00 00 c5 fa 59 45 ec " ADD_CHIPS_TO_RBX "48 39 cb"
#define CHIPS_STORY ADD_CHIPS_TO_RCX "48 0f 4f ca 48 89 ca"
#define CHIPS_TOTAL READ_CHIPS "48 8d 04 02"
#define META_USE "eb ?? 31 ff 44 89 fe " CALL "48 8b 03 48 85 c0"
#define META_GAUGE "eb ?? 31 ff 31 f6 " CALL "48 8d 05 ?? ?? ?? ?? c4 c1 7a 10 45 24"
#define META_READY "[48 8b 87 58 01 00 00] 48 3b 87 60 01 00 00 0f 94 c0 c3"
#define META_COUNT "[8b 87 88 01 00 00] c3 90 90 90 90 90 90 90 90 90"
#define ACTIVE_UNIT USE_WEAPON_EARLIER "0c 03 00 00 08"
#define TERMINAL TERMINAL_GAUGE "90 00 00 00 48 8b 80 a0 01 00 00 48 8b 40 18 48 85 c0 74 ?? 48 83 b8 c0 06 00 00 00 74 ?? c5 fa 2a 80 b0 02 00 00"

static const CodeForm kUsa = {
    LAYOUT_EARLIER(0x2ac, 0x2b4, 0xb0, 0xc8),
    {REG(r13), REG(r12), 0, -0x88, -0x3c, REG(r12)},
    {DAMAGE_USA, "c4 c1 7a 10 86 b4 02 00 00 c5 fa 5c 45 88 4c 89 f7 " CALL "bf 8f 00 00 00", EP_CHECK, WEAPON_WAIT,
     BRAIN_LOAD, EXPERIENCE_R12, CHIPS_PICKUP, CHIPS_BONUS, CHIPS_STORY, CHIPS_TOTAL, META_USE, META_GAUGE, META_READY,
     META_COUNT, ACTIVE_UNIT, TERMINAL}};

static const CodeForm kJapan103 = {
    LAYOUT_EARLIER(0x2ac, 0x2b4, 0xb0, 0xc8),
    {REG(r15), REG(r12), 0, -0x40, -0x78, REG(r12)},
    {CALLED "31 c9 84 c0 48 8b 45 90 44 0f 45 f9 [44 89 fb 44 89 b8 bc 00 00 00] 41 8b 94 24 ac 02 00 00",
     "c4 c1 7a 10 86 b4 02 00 00 c5 fa 5c 45 88 4c 89 f7 " CALL "bf 8f 00 00 00", EP_CHECK, WEAPON_WAIT, BRAIN_LOAD,
     EXPERIENCE_R12, CHIPS_PICKUP, CHIPS_BONUS, CHIPS_STORY, CHIPS_TOTAL, META_USE, META_GAUGE, META_READY, META_COUNT,
     ACTIVE_UNIT, TERMINAL}};

static const CodeForm kAsia = {
    LAYOUT_EARLIER(0x2ac, 0x2b4, 0xb0, 0xc8),
    {REG(r13), REG(r12), 0, -0x88, -0x3c, REG(rbx)},
    {DAMAGE_USA, "c4 c1 7a 10 86 b4 02 00 00 4c 89 f7 c5 fa 5c 45 88 " CALL "bf 8f 00 00 00", EP_CHECK, WEAPON_WAIT,
     BRAIN_LOAD, EXPERIENCE_RBX, CHIPS_PICKUP, CHIPS_BONUS, CHIPS_STORY, CHIPS_TOTAL, META_USE, META_GAUGE, META_READY,
     META_COUNT, ACTIVE_UNIT, TERMINAL}};

static const CodeForm kJapan100 = {
    LAYOUT_EARLIER(0x2a4, 0x2ac, 0xa8, 0xc0),
    {REG(rbx), REG(r13), 0, -0x48, -0x3c, REG(rbx)},
    {"41 0f 4e de 84 c0 48 8b 85 70 ff ff ff 0f 45 d9 [41 89 dc 89 98 bc 00 00 00] 45 8b b5 a4 02 00 00",
     "c4 c1 7a 10 86 ac 02 00 00 4c 89 f7 c5 fa 5c 45 88 " CALL "bf 8d 00 00 00", EP_CHECK,
     "c5 ea 2a c2 4c 89 f7 " CALL "41 8b 86 b4 02 00 00 41 89 86 b8 02 00 00", BRAIN_LOAD, EXPERIENCE_RBX,
     "c5 fa 59 83 84 01 00 00 " ADD_CHIPS_TO_RBX "48 39 cb", "c4 c1 7a 59 86 84 01 00 00 " ADD_CHIPS_TO_RBX "48 39 cb",
     CHIPS_STORY, CHIPS_TOTAL, "eb ?? 31 ff 44 89 fe " CALL "49 8b 06 48 85 c0",
     "eb ?? 31 ff 31 f6 " CALL "48 8d 05 ?? ?? ?? ?? c4 c1 7a 10 44 24 24", META_READY, META_COUNT,
     USE_WEAPON_EARLIER "08 03 00 00 08",
     TERMINAL_GAUGE "90 00 00 00 48 8b 80 a0 01 00 00 48 8b 40 18 48 85 c0 74 ?? 48 83 b8 c0 06 00 00 00 74 ?? c5 fa 2a 80 a8 02 00 00"}};

/* USA 1.02 and Japan 1.04. */
static const CodeForm kLater = {
    {0x1b4, 0x2cc, 0x2d4, 0xb0, 0xc8, 0xb0, 0x1c0, 0x18, 0xb8, 0x280, 0xf8, 0xfc, 0x29d88},
    {REG(r12), REG(r14), REG(rbx), 0, -0x3c, REG(rbx)},
    {CALLED "84 c0 48 8b 45 88 45 0f 45 e7 [44 89 a0 bc 00 00 00] b8 01 00 00 00 49 83 be 58 21 00 00 00 41 8b 96 cc 02 00 00",
     "4c 89 f7 c4 c1 7a 10 86 d4 02 00 00 c5 fa 5c 45 84 " CALL "bf 8f 00 00 00",
     "[48 8b 07 39 70 58] 0f 9e c0 c3",
     "c5 ea 2a c3 4c 89 f7 " CALL "c4 c1 7a 10 86 dc 02 00 00 c4 c1 7a 11 86 e0 02 00 00",
     ADD_BRAIN_LOAD "81 fb 0f 27 00 00 41 0f 4d de",
     "3d 3f 42 0f 00 " EXPERIENCE_CAP "[39 d8 0f 4c d8] 41 89 9f b0 03 00 00",
     "c4 c1 7a 59 87 f4 00 00 00 c5 fa 59 45 a0 " ADD_CHIPS_TO_RBX "4c 89 ee",
     "c4 c1 7a 59 86 f4 00 00 00 c5 fa 59 45 ec " ADD_CHIPS_TO_RBX "48 39 cb",
     ADD_CHIPS_TO_RCX "48 0f 4d ca 48 89 ca",
     READ_CHIPS "48 01 d0",
     "44 89 fe 48 8b b8 18 01 00 00 " CALL "48 8b 05 ?? ?? ?? ?? 31 f6",
     "31 f6 48 8b b8 18 01 00 00 " CALL "48 8b 05 ?? ?? ?? ?? 48 85 c0",
     "[48 8b 87 c8 00 00 00] 48 3b 87 d0 00 00 00 0f 94 c0 c3",
     "[8b 87 f8 00 00 00] c3 90 90 90 90 90 90 90 90 90",
     USE_WEAPON "4c 8b 3d ?? ?? ?? ?? 49 89 fc b9 80 02 00 00 49 8b 07 48 89 45 d0 48 8b 05 [?? ?? ?? ??] 48 85 c0 74 ?? 48 03 88 b8 00 00 00 4c 8b 31",
     TERMINAL_GAUGE "b0 00 00 00 48 8b 80 c0 01 00 00 48 8b 40 18 48 85 c0 74 ?? 48 83 b8 58 21 00 00 00 74 ?? c5 fa 2a 80 d0 02 00 00"}};

typedef struct {
    const char *build;
    const CodeForm *form;
    uint32_t offsets[CHEAT_SITE_COUNT];
} BuildSites;

static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", &kUsa,
     {0xbd092, 0xff472, 0xcbfa0, 0xff508, 0x10448a, 0x1f48eb, 0x107732, 0x10667b, 0x36c3bb, 0x106566, 0x103075, 0x10308f,
      0x1087f0, 0x108ee0, 0xff34b, 0x2191fd}},
    {"CUSA19610-1.01", &kUsa,
     {0xbda32, 0xffe12, 0xcc940, 0xffea8, 0x104e2a, 0x1f529b, 0x1080d2, 0x10701b, 0x36cd4b, 0x106f06, 0x103a15, 0x103a2f,
      0x109190, 0x109880, 0xffceb, 0x219bad}},
    {"CUSA19610-1.02", &kLater,
     {0xbb42b, 0xfcbcb, 0xc9260, 0xfcc5f, 0x101a28, 0x1b36ed, 0x105b33, 0x104e3b, 0x327389, 0x104d26, 0x100779, 0x10078e,
      0x106ab0, 0x1071f0, 0xfcada, 0x1d8ead}},
    {"CUSA10602-1.00", &kJapan100,
     {0xb5623, 0xf33ce, 0xc3fd0, 0xf3464, 0xf792a, 0x190bfb, 0xfae67, 0xf9ded, 0x306d3a, 0xf9ce6, 0xf6b08, 0xf6b22, 0xfc080,
      0xfc780, 0xf32ab, 0x1b2cbd}},
    {"CUSA10602-1.03", &kJapan103,
     {0xbcde9, 0xff262, 0xcbd20, 0xff2f8, 0x10427a, 0x1f579b, 0x107522, 0x10646b, 0x36c44b, 0x106356, 0x102e65, 0x102e7f,
      0x1085e0, 0x108cd0, 0xff13b, 0x219d3d}},
    {"CUSA10602-1.04", &kLater,
     {0xbae6b, 0xfc60b, 0xc8ca0, 0xfc69f, 0x101468, 0x1b405d, 0x105573, 0x10487b, 0x326d49, 0x104766, 0x1001b9, 0x1001ce,
      0x1064f0, 0x106c30, 0xfc51a, 0x1d943d}},
    {"CUSA18093-1.00", &kAsia,
     {0xbf91a, 0x1022af, 0xce680, 0x102345, 0x1073aa, 0x1fd674, 0x10a956, 0x10989b, 0x37774a, 0x109786, 0x105f46, 0x105f60,
      0x10bb80, 0x10c280, 0x10218b, 0x221bcd}},
};
enum { kBuildCount = sizeof(kBuilds) / sizeof(*kBuilds), kFirstLink = CHEAT_SITE_ACTIVE_UNIT };

static const struct {
    const char *name;
    GuestHookHandler handler;
} kSites[CHEAT_SITE_COUNT] = {
    {"damage", cheat_damage_hook},
    {"EP spending", cheat_ep_spend_hook},
    {"EP check", cheat_ep_check_hook},
    {"weapon wait", cheat_weapon_wait_hook},
    {"brain load", cheat_brain_load_hook},
    {"experience", cheat_experience_hook},
    {"Meta-Chips of enemies", cheat_chips_battle_hook},
    {"Meta-Chips of results", cheat_chips_battle_hook},
    {"Meta-Chips of events", cheat_chips_story_hook},
    {"Meta-Chips in hand", cheat_chips_total_hook},
    {"Meta-Skill use", cheat_meta_spend_hook},
    {"Meta-Skill gauge", cheat_meta_spend_hook},
    {"Meta-Skill readiness", cheat_meta_ready_hook},
    {"Meta-Skill count", cheat_meta_count_hook},
    {"active unit", NULL},
    {"terminal", NULL},
};

/* Places that are changed together. */
#define SITE(name) (1u << CHEAT_SITE_##name)
static const uint32_t kGroups[] = {
    SITE(DAMAGE),
    SITE(EP_SPEND) | SITE(EP_CHECK) | SITE(ACTIVE_UNIT),
    SITE(WEAPON_WAIT),
    SITE(BRAIN_LOAD),
    SITE(EXPERIENCE),
    SITE(CHIPS_PICKUP) | SITE(CHIPS_BONUS) | SITE(CHIPS_STORY),
    SITE(CHIPS_TOTAL),
    SITE(META_USE) | SITE(META_GAUGE) | SITE(META_READY) | SITE(META_COUNT),
};
enum { kGroupCount = sizeof(kGroups) / sizeof(*kGroups) };

const char *cheat_site_name(CheatSite site) { return (unsigned)site < CHEAT_SITE_COUNT ? kSites[site].name : ""; }

uint32_t cheat_sites_needed(CheatId id) {
    switch (id) {
    case CHEAT_INFINITE_HEALTH:
    case CHEAT_DAMAGE_MULTIPLIER:
    case CHEAT_ONE_HIT_KILL: return SITE(DAMAGE);
    case CHEAT_INFINITE_TERMINAL_HEALTH: return SITE(DAMAGE) | SITE(TERMINAL);
    case CHEAT_INFINITE_EP: return SITE(EP_SPEND) | SITE(EP_CHECK) | SITE(ACTIVE_UNIT);
    case CHEAT_INSTANT_WEAPON_COOLDOWN: return SITE(WEAPON_WAIT);
    case CHEAT_NO_BRAIN_OVERLOAD: return SITE(BRAIN_LOAD);
    case CHEAT_EXPERIENCE_MULTIPLIER: return SITE(EXPERIENCE);
    case CHEAT_INFINITE_META_SKILLS: return SITE(META_USE) | SITE(META_GAUGE) | SITE(META_READY) | SITE(META_COUNT);
    case CHEAT_META_CHIPS_MULTIPLIER: return SITE(CHIPS_PICKUP) | SITE(CHIPS_BONUS) | SITE(CHIPS_STORY);
    case CHEAT_MAX_META_CHIPS: return SITE(CHIPS_TOTAL);
    case CHEAT_COUNT: break;
    }
    return ~0u;
}

static const BuildSites *sites_of(const char *build) {
    for (size_t i = 0; build && i < kBuildCount; ++i) {
        if (!strcmp(build, kBuilds[i].build)) return &kBuilds[i];
    }
    return NULL;
}

int cheat_sites_known(const char *build) { return sites_of(build) != NULL; }

const char *cheat_site_code(const char *build, CheatSite site) {
    const BuildSites *known = sites_of(build);
    return known && (unsigned)site < CHEAT_SITE_COUNT ? known->form->code[site] : NULL;
}

/* -------------------------------------------------------------- signatures --- */

enum { kMostCode = 112 };

typedef struct {
    short code[kMostCode];
    size_t length, hook, hook_length;
    uint32_t found, first; /* how often in the image, and the hook's offset in the first one */
} Pattern;

static int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static void read_pattern(const char *text, Pattern *pattern) {
    memset(pattern, 0, sizeof(*pattern));
    while (*text && pattern->length < kMostCode) {
        if (*text == '[') pattern->hook = pattern->length;
        if (*text == ']') pattern->hook_length = pattern->length - pattern->hook;
        if (*text == ' ' || *text == '[' || *text == ']') {
            ++text;
            continue;
        }
        pattern->code[pattern->length++] = *text == '?' ? CODE_ANY : (short)(digit(text[0]) << 4 | digit(text[1]));
        text += 2;
    }
}

static void find_patterns(const uint8_t *image, uint64_t size, const CodeForm *form, Pattern patterns[CHEAT_SITE_COUNT]) {
    uint32_t starting[256] = {0};
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
        read_pattern(form->code[site], &patterns[site]);
        starting[(uint8_t)patterns[site].code[0]] |= 1u << site;
    }
    for (uint64_t at = 0; at < size; ++at) {
        for (uint32_t left = starting[image[at]]; left; left &= left - 1) {
            Pattern *pattern = &patterns[__builtin_ctz(left)];
            if (pattern->length > size - at || !code_signature_matches(image + at, pattern->code, pattern->length)) continue;
            if (!pattern->found++) pattern->first = (uint32_t)(at + pattern->hook);
        }
    }
}

CheatSitesLocate cheat_sites_locate(const uint8_t *image, uint64_t size, const char *build,
                                    CheatSiteFound sites[CHEAT_SITE_COUNT], char *why, size_t why_size) {
    CheatSiteFound scratch[CHEAT_SITE_COUNT];
    if (!sites) sites = scratch;
    memset(sites, 0, sizeof(*sites) * CHEAT_SITE_COUNT);
    if (why && why_size) why[0] = 0;
    const BuildSites *known = sites_of(build);
    if (!known) return CHEAT_SITES_UNKNOWN_BUILD;
    Pattern patterns[CHEAT_SITE_COUNT];
    find_patterns(image, size, known->form, patterns);
    CheatSitesLocate result = CHEAT_SITES_FOUND;
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const Pattern *pattern = &patterns[site];
        const uint32_t offset = known->offsets[site];
        sites[site] = (CheatSiteFound){offset, (uint8_t)pattern->hook_length, site < kFirstLink,
                                       pattern->found == 1 && pattern->first == offset};
        if (sites[site].right || result == CHEAT_SITES_MISMATCH) continue;
        result = CHEAT_SITES_MISMATCH;
        if (why && why_size) {
            const char *problem = pattern->found > 1 ? "code found more than once" : pattern->found ? "code moved" : "code differs";
            snprintf(why, why_size, "%s at 0x%x: %s", kSites[site].name, (unsigned)offset, problem);
        }
    }
    return result;
}

typedef struct {
    uint32_t found, first;
} Times;

static const CodeForm *const kForms[] = {&kUsa, &kLater, &kJapan100, &kJapan103, &kAsia};
enum { kFormCount = sizeof(kForms) / sizeof(*kForms) };

/* The first of the builds compared with that has the form. */
static const char *build_of(const CodeReferences *references, const CodeForm *form) {
    for (size_t i = 0; i < kBuildCount; ++i) {
        if (kBuilds[i].form == form && code_reference(references, kBuilds[i].build)) return kBuilds[i].build;
    }
    return NULL;
}

static uint32_t known_point(const char *build, size_t point) {
    const BuildSites *known = sites_of(build);
    return known && point < CHEAT_SITE_COUNT ? known->offsets[point] : 0;
}

static const uint8_t *variable_at(const uint8_t *image, uint64_t size, const CheatSiteFound *site);

/* The getter `mov eax, [rdi + number]; ret` that is called right beside a call of the readiness test. Its few bytes are the
 * same in getters of other classes, so its callers tell it. 0 when nothing of that kind is called, or several are. */
static uint32_t count_beside_readiness(const uint8_t *image, uint64_t size, uint32_t ready) {
    enum { BESIDE = 0x40, CALL_LENGTH = 5, GETTER_LENGTH = 7 };
    uint32_t count = 0;
    for (uint64_t at = 0; (at = code_next_call(image, size, ready, at)) != UINT64_MAX; ++at) {
        const uint64_t last = at + BESIDE < size ? at + BESIDE : size;
        for (uint64_t near = at > BESIDE ? at - BESIDE : 0; near < last; ++near) {
            const uint32_t getter = near == at ? 0 : code_call_target(image, size, near);
            if (!getter || (uint64_t)getter + GETTER_LENGTH > size || image[getter] != 0x8b || image[getter + 1] != 0x87 || image[getter + 6] != 0xc3)
                continue;
            if (count && count != getter) return 0;
            count = getter;
        }
    }
    return count;
}

typedef struct {
    const uint8_t *image;
    uint64_t size;
    const CodeReferences *references;
} Searched;

static uint32_t known_place(const void *context, size_t build, size_t place) {
    const CodeReferences *const references = ((const Searched *)context)->references;
    return build < kBuildCount && code_reference(references, kBuilds[build].build) ? kBuilds[build].offsets[place] : 0;
}

static int is_found(const CodeShapePlace *place) { return place->how != CODE_FOUND_NOT && place->how != CODE_FOUND_CLOSED; }

/* How far behind the count the function lies that a Meta-Skill's use calls, and behind the readiness the gauge's. */
static const struct {
    uint8_t use, gauge;
} kMetaFunctions[kBuildCount] = {{0x70, 0x20}, {0x70, 0x20}, {0x70, 0x20}, {0x70, 0x20}, {0x70, 0x20}, {0x70, 0x20}, {0x70, 0x20}};

/* 0 when the builds compared with do not agree. */
static uint32_t known_distance(const CodeReferences *references, int gauge) {
    uint32_t distance = 0;
    for (size_t i = 0; i < kBuildCount; ++i) {
        const uint32_t there = gauge ? kMetaFunctions[i].gauge : kMetaFunctions[i].use;
        if (!code_reference(references, kBuilds[i].build)) continue;
        if (distance && distance != there) return 0;
        distance = there;
    }
    return distance;
}

/* The only call of a function in a part of the image, 0 when there is none or another one. */
static uint32_t only_call(const Searched *searched, uint32_t function, uint64_t from, uint64_t to) {
    const uint64_t call = code_next_call(searched->image, searched->size, function, from);
    return call < to && code_next_call(searched->image, searched->size, function, call + 1) >= to ? (uint32_t)call : 0;
}

static void learn_call(const Searched *searched, CodeShapePlace *places, CheatSite site, CheatSite before, uint64_t from, uint64_t to) {
    const uint32_t distance = known_distance(searched->references, site == CHEAT_SITE_META_GAUGE);
    if (places[site].how != CODE_FOUND_NOT || !is_found(&places[before]) || !distance) return;
    const uint32_t at = only_call(searched, places[before].at + distance, from, to);
    if (at) places[site] = (CodeShapePlace){CODE_FOUND_RELATION, at, before, 0, 0, 0, 0};
}

static void learn_places(void *context, CodeShapePlace *places) {
    enum { AFTER_USE = 0x40 };
    const Searched *searched = context;
    CodeShapePlace *const count = &places[CHEAT_SITE_META_COUNT], *const use = &places[CHEAT_SITE_META_USE];
    if (count->how == CODE_FOUND_NOT && is_found(&places[CHEAT_SITE_META_READY])) {
        const uint32_t at = count_beside_readiness(searched->image, searched->size, places[CHEAT_SITE_META_READY].at);
        if (at) *count = (CodeShapePlace){CODE_FOUND_RELATION, at, CHEAT_SITE_META_READY, 0, 0, 0, 0};
    }
    learn_call(searched, places, CHEAT_SITE_META_USE, CHEAT_SITE_META_COUNT, 0, searched->size);
    if (is_found(use)) learn_call(searched, places, CHEAT_SITE_META_GAUGE, CHEAT_SITE_META_READY, use->at + 1, (uint64_t)use->at + AFTER_USE);
}

static int place_fits(const void *context, size_t site, uint32_t at) {
    const Searched *searched = context;
    const CheatSiteFound found = {at, 4, 0, 1};
    return site < kFirstLink || ((uint64_t)at + 4 <= searched->size && variable_at(searched->image, searched->size, &found));
}

/* The places the bytes of no known form lead to, by their structure. */
static void find_shapes(const uint8_t *image, uint64_t size, const CodeReferences *references, const Pattern best[CHEAT_SITE_COUNT],
                        CodeShapePlace places[CHEAT_SITE_COUNT]) {
    CodeShape shapes[kFormCount][CHEAT_SITE_COUNT] = {{{0}}};
    Pattern(*const patterns)[CHEAT_SITE_COUNT] = malloc(kFormCount * sizeof(*patterns));
    Searched searched = {image, size, references};
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const uint32_t found = best[site].found;
        places[site].how = !found ? CODE_FOUND_NOT : found == 1 ? CODE_FOUND_EXACT : CODE_FOUND_CLOSED;
        places[site].at = found ? best[site].first : 0;
    }
    for (size_t i = 0; patterns && i < kFormCount; ++i) {
        if (!build_of(references, kForms[i])) continue;
        for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
            read_pattern(kForms[i]->code[site], &patterns[i][site]);
            shapes[i][site] = (CodeShape){patterns[i][site].code, patterns[i][site].length, patterns[i][site].hook};
        }
    }
    const CodeShapeSearch search = {kFormCount, CHEAT_SITE_COUNT, CHEAT_SITE_COUNT, &shapes[0][0], kBuildCount, known_place, &searched, learn_places, place_fits, NULL, NULL, NULL};
    if (patterns) code_shape_find(image, size, &search, places);
    free(patterns);
}

static void survey_points(const uint8_t *image, uint64_t size, const CodeReferences *references, const CodeForm *form,
                          const Pattern best[CHEAT_SITE_COUNT], const Times times[kFormCount][CHEAT_SITE_COUNT],
                          const CodeShapePlace places[CHEAT_SITE_COUNT], CodeSurvey *survey) {
    survey->known = known_point;
    survey->undecided = "the offsets in the game's units and pilots come with the form; the code found names only some of them";
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const Pattern *pattern = &best[site];
        CodePoint *const point = code_survey_point(survey, kSites[site].name, 1, pattern->found, pattern->first, (uint32_t)pattern->hook_length);
        code_survey_near(point, image, size, pattern->code, pattern->length, (uint32_t)pattern->hook);
        for (size_t i = 0; !pattern->found && i < kFormCount && !point->other_form; ++i) {
            if (kForms[i] == form || times[i][site].found != 1) continue;
            point->other_form = build_of(references, kForms[i]);
            point->other_offset = times[i][site].first;
        }
        if (site == CHEAT_SITE_META_COUNT && !pattern->found && best[CHEAT_SITE_META_READY].found != 1) point->needs = kSites[CHEAT_SITE_META_READY].name;
        if (!pattern->found)
            code_survey_found(point, image, size, &places[site], kSites[places[site].beside].name);
        if (site < kFirstLink || point->found != 1) continue;
        const CheatSiteFound found = {point->offset, 4, 0, 1};
        const uint8_t *variable = variable_at(image, size, &found);
        if (variable) code_survey_value(survey, site == CHEAT_SITE_TERMINAL ? "terminal variable" : "active unit variable", (uint32_t)(variable - image));
        else point->problem = "leads to no variable of the image";
    }
}

void cheat_sites_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey) {
    static const char kOtherCount[] = "another getter is called beside the Meta-Skill readiness";
    static const char *const kNames[kGroupCount] = {"damage and terminal", "EP", "weapon wait", "brain load",
                                                    "experience", "Meta-Chip gains", "Meta-Chips in hand", "Meta-Skills"};
    memset(survey, 0, sizeof(*survey));
    Times times[kFormCount][CHEAT_SITE_COUNT] = {0};
    Pattern best[CHEAT_SITE_COUNT], tried[CHEAT_SITE_COUNT];
    const CodeForm *form = NULL;
    unsigned most = 0;
    for (size_t i = 0; i < kFormCount; ++i) {
        unsigned once = 0;
        if (!build_of(references, kForms[i])) continue;
        find_patterns(image, size, kForms[i], tried);
        for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
            once += tried[site].found == 1;
            times[i][site] = (Times){tried[site].found, tried[site].first};
        }
        if (form && once <= most) continue;
        form = kForms[i];
        most = once;
        memcpy(best, tried, sizeof(best));
    }
    if (!form) return;
    const uint32_t ready = best[CHEAT_SITE_META_READY].found == 1 ? best[CHEAT_SITE_META_READY].first : 0;
    const uint32_t counted = ready ? count_beside_readiness(image, size, ready) : 0;
    if (!ready && best[CHEAT_SITE_META_COUNT].found) {
        best[CHEAT_SITE_META_COUNT].found = 0;
        --most;
        for (size_t i = 0; i < kFormCount; ++i) times[i][CHEAT_SITE_META_COUNT].found = 0;
    }
    CodeShapePlace places[CHEAT_SITE_COUNT] = {{0}};
    find_shapes(image, size, references, best, places);
    survey_points(image, size, references, form, best, times, places, survey);
    if (counted && best[CHEAT_SITE_META_COUNT].found == 1 && best[CHEAT_SITE_META_COUNT].first != counted) {
        survey->points[CHEAT_SITE_META_COUNT].problem = kOtherCount;
        snprintf(survey->problem, sizeof(survey->problem), "%s: %s", kSites[CHEAT_SITE_META_COUNT].name, kOtherCount);
    }
    for (size_t group = 0; group < kGroupCount; ++group) {
        uint32_t expected = 0, found = 0, offset = 0;
        const uint32_t wanted = kGroups[group] | (group == 0 ? SITE(TERMINAL) : 0);
        int complete = 1;
        for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
            if (!(wanted >> site & 1)) continue;
            ++expected;
            found += best[site].found;
            complete = complete && best[site].found;
            if (best[site].found && !offset) offset = best[site].first;
        }
        if (!complete && found >= expected) found = expected - 1;
        code_survey_check(survey, kNames[group], expected, found, offset);
    }
    if (most != CHEAT_SITE_COUNT) return;
    survey->validated = 1;
    for (size_t i = 0; i < kBuildCount; ++i) {
        if (kBuilds[i].form == form && code_reference(references, kBuilds[i].build)) code_survey_like(survey, kBuilds[i].build);
    }
    for (unsigned site = 0; site < kFirstLink; ++site) {
        code_survey_range(survey, best[site].first, (uint32_t)best[site].hook_length);
    }
}

void cheat_sites_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) { cheat_sites_survey_with(image, size, NULL, survey); }

/* ------------------------------------------------------------ installation --- */

size_t cheat_sites_stub_bytes(void) { return kFirstLink * guest_hook_stub_size(); }

/* The address of the variable a displacement in the code stands for. */
static const uint8_t *variable_at(const uint8_t *image, uint64_t size, const CheatSiteFound *site) {
    if (!site->right) return NULL;
    int32_t displacement;
    memcpy(&displacement, image + site->offset, 4);
    const int64_t offset = (int64_t)site->offset + 4 + displacement;
    return offset >= 0 && offset % 8 == 0 && (uint64_t)offset + 8 <= size ? image + offset : NULL;
}

static uint32_t install_group(uint8_t *image, uint64_t size, uint64_t entry, const CheatSiteFound sites[CHEAT_SITE_COUNT],
                              uint32_t group, uint8_t *stubs, size_t stubs_size, size_t *used) {
    GuestHook hooks[CHEAT_SITE_COUNT];
    size_t count = 0;
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) {
        if (!(group >> site & 1) || !sites[site].hooked) continue;
        hooks[count] = (GuestHook){kSites[site].name, sites[site].offset, sites[site].length, {0}, kSites[site].handler};
        memcpy(hooks[count].original, image + sites[site].offset, sites[site].length);
        ++count;
    }
    const GuestImageId id = {size, entry};
    size_t bad = 0;
    const GuestHookStatus status =
        guest_hooks_install(image, size, entry, &id, hooks, count, stubs + *used, stubs_size - *used, &bad);
    if (status != GUEST_HOOK_OK) {
        printf("Cheats: %s not installed: %s\n", hooks[bad].name, guest_hook_status_text(status));
        return 0;
    }
    *used += count * guest_hook_stub_size();
    return group;
}

int cheat_sites_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs, size_t stubs_size) {
    CheatSiteFound sites[CHEAT_SITE_COUNT];
    char why[160];
    const CheatSitesLocate located = cheat_sites_locate(image, size, build, sites, why, sizeof(why));
    if (located == CHEAT_SITES_UNKNOWN_BUILD) {
        for (int id = 0; id < CHEAT_COUNT; ++id) cheat_set_unavailable((CheatId)id, "Not available for this version of the game.");
        printf("Cheats: not installed: not a verified game build\n");
        return 0;
    }
    if (located == CHEAT_SITES_MISMATCH) printf("Cheats: the code of %s is not the verified one (%s)\n", build, why);

    const CodeForm *form = sites_of(build)->form;
    const CheatGame game = {&form->layout, &form->registers, image, size,
                            variable_at(image, size, &sites[CHEAT_SITE_TERMINAL]),
                            variable_at(image, size, &sites[CHEAT_SITE_ACTIVE_UNIT])};
    uint32_t right = 0, working = 0;
    for (unsigned site = 0; site < CHEAT_SITE_COUNT; ++site) right |= (uint32_t)sites[site].right << site;
    if (!game.terminal_root) right &= ~SITE(TERMINAL);
    if (!game.active_root) right &= ~SITE(ACTIVE_UNIT);
    cheat_hooks_configure(&game);
    size_t used = 0;
    for (size_t group = 0; group < kGroupCount; ++group) {
        if ((right & kGroups[group]) == kGroups[group])
            working |= install_group(image, size, entry, sites, kGroups[group], stubs, stubs_size, &used);
    }
    working |= right & SITE(TERMINAL);

    int available = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const uint32_t needed = cheat_sites_needed((CheatId)id);
        const int works = (working & needed) == needed;
        cheat_set_unavailable((CheatId)id, works ? NULL : "Not available: the game's code is not the expected one.");
        if (!works) printf("Cheats: %s is unavailable\n", cheat_info((CheatId)id)->name);
        available += works;
    }
    printf("Cheats: %d of %d available, %zu hooks (executable code of %s)\n", available, CHEAT_COUNT,
           used / guest_hook_stub_size(), build);
    return available;
}
