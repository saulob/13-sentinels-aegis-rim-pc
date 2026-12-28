#include "skip_intro.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "code_shape.h"
#include "code_signature.h"

/* The logo scene's wait: the layout-finished test, then the button poll; either advances to the fade-out state. The
 * Western executables branch to the advance; the Japanese and Asian ones fall through to it and branch to the wait. */
static const short kSceneWestern[] = {
    0x48, 0x8d, 0x05, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,       /* lea rax, [rip+...] */
    0x8b, 0x40, 0x34,                                               /* mov eax, [rax+0x34] */
    0x41, 0x85, 0x87, CODE_ANY, CODE_ANY, 0x00, 0x00,               /* test [r15+...], eax */
    0x0f, 0x85, 0xda, 0x00, 0x00, 0x00,                             /* jne advance */
    0x48, 0x89, 0xdf,                                               /* mov rdi, rbx */
    0xe8, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,                   /* call any_player_pressed */
    0x84, 0xc0,                                                     /* test al, al */
    0x0f, 0x85, 0xca, 0x00, 0x00, 0x00,                             /* jne advance */
    0xe9, 0xd6, 0x00, 0x00, 0x00,                                   /* jmp stay */
};

static const short kSceneRegisterTest[] = {
    0x41, 0x8b, 0x87, CODE_ANY, CODE_ANY, 0x00, 0x00,               /* mov eax, [r15+...] */
    0x48, 0x8d, 0x0d, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,       /* lea rcx, [rip+...] */
    0x85, 0x41, 0x34,                                               /* test [rcx+0x34], eax */
    0x75, 0x0c,                                                     /* jne advance */
    0x48, 0x89, 0xdf,                                               /* mov rdi, rbx */
    0xe8, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,                   /* call any_player_pressed */
    0x84, 0xc0,                                                     /* test al, al */
    0x74, CODE_ANY,                                                 /* je stay */
    0x0f, 0xb7, 0x43, 0x16,                                         /* advance: movzx eax, word [rbx+0x16] */
};

static const short kSceneFallThrough[] = {
    0x48, 0x8d, 0x05, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,       /* lea rax, [rip+...] */
    0x8b, 0x40, 0x34,                                               /* mov eax, [rax+0x34] */
    0x41, 0x85, 0x87, CODE_ANY, CODE_ANY, 0x00, 0x00,               /* test [r15+...], eax */
    0x75, 0x10,                                                     /* jne advance */
    0x48, 0x89, 0xdf,                                               /* mov rdi, rbx */
    0xe8, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,                   /* call any_player_pressed */
    0x84, 0xc0,                                                     /* test al, al */
    0x0f, 0x84, CODE_ANY, CODE_ANY, 0x00, 0x00,                     /* je stay */
    0x0f, 0xb7, 0x43, 0x16,                                         /* advance: movzx eax, word [rbx+0x16] */
};

typedef struct {
    const short *code;
    size_t length;
    uint32_t call; /* offset of the poll call in the scene code */
} SceneShape;

#define SHAPE(code, call) {code, sizeof(code) / sizeof(*code), call}
static const SceneShape kWestern = SHAPE(kSceneWestern, 26);
static const SceneShape kRegisterTest = SHAPE(kSceneRegisterTest, 22);
static const SceneShape kFallThrough = SHAPE(kSceneFallThrough, 22);
static const SceneShape *const kShapes[] = {&kWestern, &kRegisterTest, &kFallThrough};
enum { kCallLength = 5 };

/* any_player_pressed: walks the player pads through the scene's input mask. */
static const short kPoll[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x4c, 0x8d, 0x35, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,
    0x8b, 0x87, CODE_ANY, 0x00, 0x00, 0x00, 0x48, 0x89, 0xfb, 0x41, 0x8b, 0x4e, 0x04, 0x85, 0xc1, 0x74,
};

typedef struct {
    const char *build;
    const SceneShape *shape;
    uint32_t scene;
    uint32_t poll;
} BuildSite;

static const BuildSite kBuilds[] = {
    {"CUSA19610-1.00", &kWestern, 0x3aff4d, 0x36f400},
    {"CUSA19610-1.01", &kWestern, 0x3b143d, 0x36fd90},
    {"CUSA19610-1.02", &kWestern, 0x36a92d, 0x32a410},
    {"CUSA10602-1.00", &kRegisterTest, 0x3478a5, 0x309cc0},
    {"CUSA10602-1.03", &kFallThrough, 0x3af6c5, 0x36f480},
    {"CUSA10602-1.04", &kFallThrough, 0x368d02, 0x329db0},
    {"CUSA18093-1.00", &kRegisterTest, 0x3b9bc5, 0x37a840},
};

static atomic_int armed;

void skip_intro_arm(void) { atomic_store(&armed, 1); }

int skip_intro_claim(void) { return atomic_exchange(&armed, 0); }

/* At the poll call: a claimed press returns true without polling. */
void GUEST_HOOK_ABI skip_intro_hook(GuestRegs *regs) {
    if (!skip_intro_claim()) return;
    regs->rax = 1;
    regs->skip = 1;
}

static SkipIntroLocate mismatch(char *why, size_t why_size, const char *format, ...) {
    if (why && why_size) {
        va_list args;
        va_start(args, format);
        vsnprintf(why, why_size, format, args);
        va_end(args);
    }
    return SKIP_INTRO_MISMATCH;
}

static SkipIntroLocate check_site(const uint8_t *image, uint64_t size, const BuildSite *known, uint32_t *site, char *why,
                                  size_t why_size) {
    uint64_t first = 0;
    const size_t scenes = code_signature_count(image, size, known->shape->code, known->shape->length, &first);
    if (scenes == 0) return mismatch(why, why_size, "logo scene code: not found");
    if (scenes > 1) return mismatch(why, why_size, "logo scene code: ambiguous (%zu matches, expected 1)", scenes);
    if (first != known->scene)
        return mismatch(why, why_size, "logo scene code: unique match at 0x%llx, expected 0x%x", (unsigned long long)first,
                        (unsigned)known->scene);
    const uint32_t call = known->scene + known->shape->call;
    int32_t displacement;
    memcpy(&displacement, image + call + 1, 4);
    const int64_t target = (int64_t)call + kCallLength + displacement;
    if (target != (int64_t)known->poll)
        return mismatch(why, why_size, "button poll call: target 0x%llx, expected 0x%x", (unsigned long long)target,
                        (unsigned)known->poll);
    if ((uint64_t)known->poll + sizeof(kPoll) / sizeof(*kPoll) > size)
        return mismatch(why, why_size, "button poll function: outside the image");
    if (!code_signature_matches(image + known->poll, kPoll, sizeof(kPoll) / sizeof(*kPoll)))
        return mismatch(why, why_size, "button poll function at 0x%x: code differs", (unsigned)known->poll);
    if (site) *site = call;
    return SKIP_INTRO_FOUND;
}

SkipIntroLocate skip_intro_locate_why(const uint8_t *image, uint64_t size, const char *build, uint32_t *site, char *why,
                                      size_t why_size) {
    if (why && why_size) why[0] = 0;
    for (size_t i = 0; build && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (!strcmp(build, kBuilds[i].build)) return check_site(image, size, &kBuilds[i], site, why, why_size);
    }
    return SKIP_INTRO_UNKNOWN_BUILD;
}

SkipIntroLocate skip_intro_locate(const uint8_t *image, uint64_t size, const char *build, uint32_t *site) {
    return skip_intro_locate_why(image, size, build, site, NULL, 0);
}

enum { kScenePoint, kCallPoint, kPollPoint, kPollLength = sizeof(kPoll) / sizeof(*kPoll) };

static uint32_t known_point(const char *build, size_t point) {
    for (size_t i = 0; i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (strcmp(build, kBuilds[i].build)) continue;
        return point == kScenePoint ? kBuilds[i].scene : point == kCallPoint ? kBuilds[i].scene + kBuilds[i].shape->call : kBuilds[i].poll;
    }
    return 0;
}

static int shape_known(const CodeReferences *references, const SceneShape *shape) {
    for (size_t i = 0; i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (kBuilds[i].shape == shape && code_reference(references, kBuilds[i].build)) return 1;
    }
    return 0;
}

static uint32_t known_nowhere(const void *context, size_t build, size_t place) {
    (void)context, (void)build, (void)place;
    return 0;
}

static uint32_t called_poll(const void *context, size_t site) {
    (void)site;
    return *(const uint32_t *)context;
}

/* The places of the second search, which starts from the call the first one found. */
enum { kWaitCall, kWaitScene, kWaitPlaces, kMostBeforeCall = 0x40 };

typedef struct {
    const CodeReferences *references;
    uint32_t call;
} Wait;

static uint32_t known_wait(const void *context, size_t build, size_t place) {
    const Wait *const wait = context;
    if (!code_reference(wait->references, kBuilds[build].build)) return 0;
    return kBuilds[build].scene + (place == kWaitCall ? kBuilds[build].shape->call : 0);
}

static int before_call(const void *context, size_t site, uint32_t at) {
    const Wait *const wait = context;
    return site != kWaitScene || (at < wait->call && wait->call - at <= kMostBeforeCall);
}

/* Where the wait begins, by its structure just before the call. */
static CodeShapePlace find_scene(const uint8_t *image, uint64_t size, const CodeReferences *references, uint32_t call) {
    enum { SHAPES = sizeof(kShapes) / sizeof(*kShapes) };
    CodeShape shapes[SHAPES][kWaitPlaces] = {{{0}}};
    CodeShapePlace places[kWaitPlaces] = {{0}};
    Wait wait = {references, call};
    for (size_t i = 0; i < SHAPES; ++i)
        if (shape_known(references, kShapes[i])) shapes[i][kWaitScene] = (CodeShape){kShapes[i]->code, kShapes[i]->length, 0};
    places[kWaitCall] = (CodeShapePlace){CODE_FOUND_EXACT, call, 0, 0, 0, 0, 0};
    const CodeShapeSearch search = {SHAPES, kWaitPlaces, kWaitPlaces, &shapes[0][0], sizeof(kBuilds) / sizeof(*kBuilds),
                                    known_wait, &wait, NULL, before_call, NULL, NULL, NULL};
    code_shape_find(image, size, &search, places);
    return places[kWaitScene];
}

/* The scene's poll call by its structure: among the calls of the poll function, the one with the wait's code around it. */
static CodeShapePlace find_call(const uint8_t *image, uint64_t size, const CodeReferences *references, uint32_t poll) {
    enum { SHAPES = sizeof(kShapes) / sizeof(*kShapes) };
    CodeShape shapes[SHAPES] = {{0}};
    CodeShapePlace place = {0};
    for (size_t i = 0; i < SHAPES; ++i)
        if (shape_known(references, kShapes[i])) shapes[i] = (CodeShape){kShapes[i]->code, kShapes[i]->length, kShapes[i]->call};
    const CodeShapeSearch search = {SHAPES, 1, 1, shapes, 0, known_nowhere, &poll, NULL, NULL, called_poll, NULL, NULL};
    code_shape_find(image, size, &search, &place);
    return place;
}

static void survey_points(const uint8_t *image, uint64_t size, const CodeReferences *references, size_t scenes, uint32_t scene,
                          const SceneShape *shape, CodeSurvey *survey) {
    static const char kSceneName[] = "logo scene code", kCallName[] = "button poll call", kPollName[] = "button poll function";
    survey->known = known_point;
    CodePoint *const code = code_survey_point(survey, kSceneName, 1, (uint32_t)scenes, scene, shape ? (uint32_t)shape->length : 0);
    if (!shape) {
        for (size_t i = 0; i < sizeof(kShapes) / sizeof(*kShapes); ++i) {
            if (shape_known(references, kShapes[i])) code_survey_near(code, image, size, kShapes[i]->code, kShapes[i]->length, 0);
        }
        uint64_t poll = 0;
        CodePoint *const call = code_survey_point(survey, kCallName, 1, 0, 0, kCallLength);
        call->needs = kSceneName;
        const size_t polls = code_signature_count(image, size, kPoll, kPollLength, &poll);
        code_survey_near(code_survey_point(survey, kPollName, 1, (uint32_t)polls, (uint32_t)poll, kPollLength), image, size, kPoll,
                         kPollLength, 0);
        if (polls != 1) return;
        const CodeShapePlace place = find_call(image, size, references, (uint32_t)poll);
        code_survey_found(call, image, size, &place, kPollName);
        if (call->found != 1) return;
        const CodeShapePlace scene_place = find_scene(image, size, references, call->offset);
        code_survey_found(code, image, size, &scene_place, kCallName);
        return;
    }
    const uint32_t call = scene + shape->call;
    int32_t displacement;
    memcpy(&displacement, image + call + 1, 4);
    const int64_t poll = (int64_t)call + kCallLength + displacement;
    const int inside = poll >= 0 && (uint64_t)poll + kPollLength <= size;
    code_survey_point(survey, kCallName, 1, (uint32_t)(poll >= 0 && (uint64_t)poll < size), call, kCallLength);
    CodePoint *const function = code_survey_point(survey, kPollName, 1, (uint32_t)inside, (uint32_t)poll, kPollLength);
    if (inside && !code_signature_matches(image + poll, kPoll, kPollLength)) function->problem = "code differs";
}

void skip_intro_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey) {
    memset(survey, 0, sizeof(*survey));
    size_t scenes = 0;
    uint64_t scene = 0;
    const SceneShape *shape = NULL;
    for (size_t i = 0; i < sizeof(kShapes) / sizeof(*kShapes); ++i) {
        uint64_t first = 0;
        if (!shape_known(references, kShapes[i])) continue;
        const size_t matches = code_signature_count(image, size, kShapes[i]->code, kShapes[i]->length, &first);
        if (matches && !scenes) {
            scene = first;
            shape = kShapes[i];
        }
        scenes += matches;
    }
    code_survey_check(survey, "logo scene code", 1, (uint32_t)scenes, (uint32_t)scene);
    survey_points(image, size, references, scenes, (uint32_t)scene, shape, survey);
    if (!shape) return;
    for (size_t i = 0; i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (kBuilds[i].shape == shape && code_reference(references, kBuilds[i].build)) code_survey_like(survey, kBuilds[i].build);
    }
    const uint32_t call = (uint32_t)scene + shape->call;
    int32_t displacement;
    memcpy(&displacement, image + call + 1, 4);
    const int64_t poll = (int64_t)call + kCallLength + displacement;
    const int inside = poll >= 0 && (uint64_t)poll < size;
    code_survey_check(survey, "button poll call", 1, (uint32_t)inside, call);
    if (!inside) return;
    const BuildSite found = {"", shape, (uint32_t)scene, (uint32_t)poll};
    survey->validated = 1;
    check_site(image, size, &found, NULL, survey->problem, sizeof(survey->problem));
    code_survey_range(survey, call, kCallLength);
}

void skip_intro_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) { skip_intro_survey_with(image, size, NULL, survey); }

size_t skip_intro_stub_bytes(void) { return guest_hook_stub_size(); }

int skip_intro_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs,
                       size_t stubs_size) {
    uint32_t site = 0;
    char why[160];
    switch (skip_intro_locate_why(image, size, build, &site, why, sizeof(why))) {
    case SKIP_INTRO_FOUND: break;
    case SKIP_INTRO_UNKNOWN_BUILD:
        printf("Skip Intro: not installed: not a verified game build\n");
        return 0;
    case SKIP_INTRO_MISMATCH:
        printf("Skip Intro: not installed: the logo scene code of %s is not the verified one (%s); the game's own behavior is kept\n",
               build, why);
        return 0;
    }
    GuestHook hook = {"skip intro", site, kCallLength, {0}, skip_intro_hook};
    memcpy(hook.original, image + site, kCallLength);
    const GuestImageId id = {size, entry};
    size_t bad = 0;
    const GuestHookStatus status = guest_hooks_install(image, size, entry, &id, &hook, 1, stubs, stubs_size, &bad);
    if (status != GUEST_HOOK_OK) {
        printf("Skip Intro: not installed: %s\n", guest_hook_status_text(status));
        return 0;
    }
    skip_intro_arm();
    printf("Skip Intro: hook installed at 0x%x\n", (unsigned)site);
    return 1;
}
