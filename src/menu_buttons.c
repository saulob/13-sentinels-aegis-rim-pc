#include "menu_buttons.h"

#include <stdio.h>
#include <string.h>

#include "code_signature.h"

#define ANY4 CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY

static const short kQuery[] = {
    0x55, 0x48, 0x89, 0xe5, 0x53, 0x48, 0x83, 0xec, 0x18,
    0x48, 0x8b, 0x1d, ANY4,                         /* mov rbx, [stack guard] */
    0x48, 0x8d, 0x75, 0xec,                         /* lea rsi, [value] */
    0xbf, 0xe8, 0x03, 0x00, 0x00,                   /* mov edi, 1000: the enter button setting */
    0x48, 0x8b, 0x03, 0x48, 0x89, 0x45, 0xf0,
    0xc7, 0x45, 0xec, 0x00, 0x00, 0x00, 0x00,
    0xe8, ANY4,                                     /* call sceSystemServiceParamGetInt */
    0x85, 0xc0, 0x0f, 0x94, 0xc0,                   /* succeeded */
    0x83, 0x7d, 0xec, 0x00, 0x48, 0x8b, 0x13, 0x0f, 0x95, 0xc1, /* value != 0 */
    0x48, 0x3b, 0x55, 0xf0, 0x75, 0x0c,
    0x20, 0xc8, 0x0f, 0xb6, 0xc0, 0x48, 0x83, 0xc4, 0x18, 0x5b, 0x5d, 0xc3,
};

static const short kLayout[] = {
    0x55, 0x48, 0x89, 0xe5, 0xe8, ANY4,             /* call query */
    0x85, 0xc0, 0x0f, 0x95, 0xc0, 0x5d, 0xc3,
};

/* Two compilers' forms of the loop that gives entries 0x20 and 0x21 of the key table the actions 2 and 1. */
static const short kSetupBranches[] = {
    0xe8, ANY4, 0x84, 0xc0, 0x74, 0x44,             /* call layout; je keep the default */
    0x48, 0xc7, 0xc0, 0xd0, 0xfc, 0xff, 0xff,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x8b, 0x4c, 0x05, 0xe0, 0x83, 0xf9, 0x20, 0x74, 0x17, 0x83, 0xf9, 0x21, 0x75, 0x1b,
    0xb9, 0x01, 0x00, 0x00, 0x00, 0xeb, 0x10,
    0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xb9, 0x02, 0x00, 0x00, 0x00, 0x89, 0x4c, 0x05, 0xe4, 0x48, 0x83, 0xc0, 0x18, 0x75, 0xd1,
};

static const short kSetupLoop[] = {
    0xe8, ANY4, 0x84, 0xc0, 0x74, 0x39,
    0x48, 0xc7, 0xc0, 0xd0, 0xfc, 0xff, 0xff, 0xeb, 0x1b,
    0x66, 0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xb9, 0x02, 0x00, 0x00, 0x00, 0x89, 0x4c, 0x05, 0xe4, 0x48, 0x83, 0xc0, 0x18, 0x74, 0x15,
    0x8b, 0x4c, 0x05, 0xe0, 0x83, 0xf9, 0x20, 0x74, 0xe8, 0x83, 0xf9, 0x21, 0x75, 0xec,
    0xb9, 0x01, 0x00, 0x00, 0x00, 0xeb, 0xe1,
};

/* {entry, action, no buttons of their own, 0}: Confirm takes action 1 (Circle), Cancel action 2 (Cross). */
static const short kDefaults[] = {
    0x20, 0, 0, 0, 0x01, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0,
    0x21, 0, 0, 0, 0x02, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0,
};

static const short kPickerBranches[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53,
    0x81, 0xff, 0xc8, 0x00, 0x00, 0x00, 0xbb, 0x17, 0x00, 0x00, 0x00,
    0x41, 0xbe, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x45, 0xdf,
    0xe8, ANY4, 0x83, 0xfb, 0x65, 0x0f, 0x87, ANY4, /* call layout; ids up to 0x65 */
    0x48, 0x8d, 0x0d, ANY4,                         /* lea rcx, [jump table] */
    0x48, 0x63, 0x14, 0x99, 0x48, 0x01, 0xca, 0xff, 0xe2,
};

static const short kPickerLoop[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x50,
    0x81, 0xff, 0xc8, 0x00, 0x00, 0x00, 0xbb, 0x17, 0x00, 0x00, 0x00,
    0x41, 0xbe, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x45, 0xdf,
    0xe8, ANY4, 0x83, 0xfb, 0x65, 0x0f, 0x87, ANY4,
    0x48, 0x8d, 0x15, ANY4,
    0x41, 0x89, 0xc7, 0x48, 0x63, 0x0c, 0x9a, 0x48, 0x01, 0xd1, 0xff, 0xe1,
};

/* The Confirm case then the Cancel case: Circle's icon and Cross's, in the order the layout asks for. */
static const short kIconsBranches[] = {
    0x84, 0xc0, 0xb8, 0x0c, 0x00, 0x00, 0x00, 0x41, 0xbe, 0x06, 0x00, 0x00, 0x00, 0xeb, 0x0d,
    0x84, 0xc0, 0xb8, 0x06, 0x00, 0x00, 0x00, 0x41, 0xbe, 0x0c, 0x00, 0x00, 0x00, 0x44, 0x0f, 0x45, 0xf0,
};

static const short kIconsLoop[] = {
    0xe8, ANY4, 0x45, 0x84, 0xff, 0x74, 0x14, 0x44, 0x0f, 0xb6, 0xf0, 0x41, 0x83, 0xc6, 0x0f, 0xeb, 0x1a,
    0xe8, ANY4, 0x45, 0x84, 0xff, 0x74, 0xec, 0x44, 0x0f, 0xb6, 0xf0, 0x41, 0x83, 0xc6, 0x07,
};

typedef struct {
    const short *code;
    size_t length;
} Pattern;

#define PATTERN(code) {code, sizeof(code) / sizeof(*code)}
static const Pattern kQueryPattern = PATTERN(kQuery), kLayoutPattern = PATTERN(kLayout), kDefaultsPattern = PATTERN(kDefaults);

typedef struct {
    Pattern setup, picker, icons;
    uint32_t table_reference; /* in the setup function, before its call to the layout test: lea of the key table */
    uint32_t picker_call, picker_table, cancel_case;
} Form;

static const Form kBranches = {PATTERN(kSetupBranches), PATTERN(kPickerBranches), PATTERN(kIconsBranches), 0x36d, 0x1b, 0x29, 15};
static const Form kLoop = {PATTERN(kSetupLoop), PATTERN(kPickerLoop), PATTERN(kIconsLoop), 0x36d, 0x1e, 0x2c, 20};
static const Form *const kForms[] = {&kBranches, &kLoop};

enum { kFirstEntry = 0x20, kEntrySize = 0x18, kConfirmIcon = 0x64, kCancelIcon = 0x65, kCallLength = 5, kLeaLength = 7 };

typedef struct {
    const char *build;
    const Form *form;
    MenuButtonsSites sites;
} BuildSites;

static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", &kBranches, {0x629950, 0x3f160, 0x42192, 0x6f41e0, 0x7ed10, 0x7eedc}},
    {"CUSA19610-1.01", &kBranches, {0x62af50, 0x3f250, 0x425b2, 0x6f6530, 0x7f6b0, 0x7f87c}},
    {"CUSA19610-1.02", &kLoop, {0x560110, 0x43160, 0x45f12, 0x6a4660, 0x800c0, 0x803c9}},
    {"CUSA10602-1.00", &kBranches, {0x5be530, 0x3fc40, 0x42ca2, 0x687e20, 0x7c7b0, 0x7c97d}},
    {"CUSA10602-1.03", &kBranches, {0x629190, 0x3ef60, 0x41f42, 0x6f4910, 0x7ea60, 0x7ec2c}},
    {"CUSA10602-1.04", &kLoop, {0x55e3a0, 0x42e40, 0x45b92, 0x6a2890, 0x7fab0, 0x7fdb9}},
    {"CUSA18093-1.00", &kBranches, {0x630900, 0x41a80, 0x44a62, 0x6fac00, 0x812c0, 0x8148c}},
};

static int64_t relative_target(const uint8_t *image, uint64_t at, uint32_t length) {
    int32_t displacement;
    memcpy(&displacement, image + at + length - 4, 4);
    return (int64_t)at + length + displacement;
}

static int jump_case(const uint8_t *image, uint64_t size, int64_t table, uint32_t id, int64_t *target) {
    const int64_t at = table + 4 * (int64_t)id;
    int32_t relative;
    if (table < 0 || (uint64_t)at + 4 > size) return 0;
    memcpy(&relative, image + at, 4);
    *target = table + relative;
    return 1;
}

static size_t find(const uint8_t *image, uint64_t size, const Pattern *pattern, uint32_t *at) {
    uint64_t first = 0;
    const size_t count = code_signature_count(image, size, pattern->code, pattern->length, &first);
    *at = (uint32_t)first;
    return count;
}

/* The layout test's code is not unique: the one that calls the query counts. */
static size_t find_layout(const uint8_t *image, uint64_t size, uint32_t query, uint32_t *at) {
    size_t count = 0;
    *at = 0;
    for (uint64_t i = 0; i + kLayoutPattern.length <= size; ++i) {
        if (!code_signature_matches(image + i, kLayoutPattern.code, kLayoutPattern.length) ||
            relative_target(image, i + 4, kCallLength) != (int64_t)query)
            continue;
        if (!count++) *at = (uint32_t)i;
    }
    return count;
}

/* The first link between the sites that does not hold, or NULL. */
static const char *broken_link(const uint8_t *image, uint64_t size, const Form *form, const MenuButtonsSites *sites) {
    if (relative_target(image, sites->layout + 4, kCallLength) != (int64_t)sites->query)
        return "the layout test does not read the setting";
    if (relative_target(image, sites->setup, kCallLength) != (int64_t)sites->layout)
        return "the key setup does not ask the layout test";
    if (sites->setup < form->table_reference ||
        image[sites->setup - form->table_reference] != 0x48 || image[sites->setup - form->table_reference + 1] != 0x8d ||
        relative_target(image, sites->setup - form->table_reference, kLeaLength) + kFirstEntry * kEntrySize !=
            (int64_t)sites->defaults)
        return "the key setup does not start from the default Confirm and Cancel";
    if (relative_target(image, sites->picker + form->picker_call, kCallLength) != (int64_t)sites->layout)
        return "the icon picker does not ask the layout test";
    const int64_t table = relative_target(image, sites->picker + form->picker_table, kLeaLength);
    int64_t confirm = 0, cancel = 0;
    if (!jump_case(image, size, table, kConfirmIcon, &confirm) || !jump_case(image, size, table, kCancelIcon, &cancel) ||
        confirm != (int64_t)sites->icons || cancel != (int64_t)sites->icons + form->cancel_case)
        return "the icon picker does not reach the Confirm and Cancel icons";
    return NULL;
}

typedef struct {
    const Form *form;
    MenuButtonsSites sites;
    size_t query, layout, setup, defaults, picker, icons;
} Found;

static Found search(const uint8_t *image, uint64_t size) {
    Found found;
    memset(&found, 0, sizeof(found));
    found.query = find(image, size, &kQueryPattern, &found.sites.query);
    if (found.query) found.layout = find_layout(image, size, found.sites.query, &found.sites.layout);
    found.defaults = find(image, size, &kDefaultsPattern, &found.sites.defaults);
    for (size_t i = 0; i < sizeof(kForms) / sizeof(*kForms); ++i) {
        uint32_t setup, picker, icons;
        const size_t setups = find(image, size, &kForms[i]->setup, &setup);
        const size_t pickers = find(image, size, &kForms[i]->picker, &picker);
        const size_t cases = find(image, size, &kForms[i]->icons, &icons);
        if (setups && !found.setup) {
            found.sites.setup = setup;
            found.form = kForms[i];
        }
        if (pickers && !found.picker) found.sites.picker = picker;
        if (cases && !found.icons) found.sites.icons = icons;
        found.setup += setups;
        found.picker += pickers;
        found.icons += cases;
    }
    return found;
}

static int unique(size_t count, uint32_t at, uint32_t expected, const char *name, char *why, size_t why_size) {
    if (!count) snprintf(why, why_size, "%s: not found", name);
    else if (count > 1) snprintf(why, why_size, "%s: ambiguous (%zu matches, expected 1)", name, count);
    else if (at != expected) snprintf(why, why_size, "%s: unique match at 0x%x, expected 0x%x", name, (unsigned)at, (unsigned)expected);
    else return 1;
    return 0;
}

MenuButtonsLocate menu_buttons_locate(const uint8_t *image, uint64_t size, const char *build, MenuButtonsSites *sites,
                                      char *why, size_t why_size) {
    if (why && why_size) why[0] = 0;
    const BuildSites *known = NULL;
    for (size_t i = 0; build && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i)
        if (!strcmp(build, kBuilds[i].build)) known = &kBuilds[i];
    if (!known) return MENU_BUTTONS_UNKNOWN_BUILD;
    const Found found = search(image, size);
    const MenuButtonsSites *at = &found.sites, *expected = &known->sites;
    if (!unique(found.query, at->query, expected->query, "enter button query", why, why_size) ||
        !unique(found.layout, at->layout, expected->layout, "layout test", why, why_size) ||
        !unique(found.setup, at->setup, expected->setup, "key setup", why, why_size) ||
        !unique(found.defaults, at->defaults, expected->defaults, "default Confirm and Cancel", why, why_size) ||
        !unique(found.picker, at->picker, expected->picker, "icon picker", why, why_size) ||
        !unique(found.icons, at->icons, expected->icons, "Confirm and Cancel icons", why, why_size))
        return MENU_BUTTONS_MISMATCH;
    const char *broken = found.form == known->form ? broken_link(image, size, found.form, at) : "the code has another form";
    if (broken) {
        snprintf(why, why_size, "%s", broken);
        return MENU_BUTTONS_MISMATCH;
    }
    if (sites) *sites = *at;
    return MENU_BUTTONS_FOUND;
}

void menu_buttons_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) {
    memset(survey, 0, sizeof(*survey));
    const Found found = search(image, size);
    code_survey_check(survey, "enter button query", 1, (uint32_t)found.query, found.sites.query);
    code_survey_check(survey, "layout test", 1, (uint32_t)found.layout, found.sites.layout);
    code_survey_check(survey, "key setup", 1, (uint32_t)found.setup, found.sites.setup);
    code_survey_check(survey, "default Confirm and Cancel", 1, (uint32_t)found.defaults, found.sites.defaults);
    code_survey_check(survey, "icon picker", 1, (uint32_t)found.picker, found.sites.picker);
    code_survey_check(survey, "Confirm and Cancel icons", 1, (uint32_t)found.icons, found.sites.icons);
    for (size_t i = 0; found.form && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i)
        if (kBuilds[i].form == found.form) code_survey_like(survey, kBuilds[i].build);
    if (found.query != 1 || found.layout != 1 || found.setup != 1 || found.defaults != 1 || found.picker != 1 || found.icons != 1)
        return;
    const char *broken = broken_link(image, size, found.form, &found.sites);
    survey->validated = 1;
    snprintf(survey->problem, sizeof(survey->problem), "%s", broken ? broken : "");
}

int menu_buttons_select(const uint8_t *image, uint64_t size, const char *build, int wanted) {
    if (!wanted) {
        puts("Japanese Menu Buttons: off, Cross confirms and Circle cancels");
        return 0;
    }
    char why[160];
    switch (menu_buttons_locate(image, size, build, NULL, why, sizeof(why))) {
    case MENU_BUTTONS_FOUND:
        printf("Japanese Menu Buttons: on, Circle confirms and Cross cancels (%s)\n", build);
        return 1;
    case MENU_BUTTONS_UNKNOWN_BUILD:
        puts("Japanese Menu Buttons: requested but unavailable: not a verified game build; Cross confirms and Circle cancels");
        break;
    case MENU_BUTTONS_MISMATCH:
        printf("Japanese Menu Buttons: requested but unavailable: the menu code of %s is not the verified one (%s); Cross confirms and Circle cancels\n",
               build, why);
        break;
    }
    return 0;
}
