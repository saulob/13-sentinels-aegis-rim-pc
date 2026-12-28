#include "capture_readback.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "code_signature.h"

/* detileSurfaceRegion(out, tiled, const TilingParameters *, const Region *, pitch, slice pitch) */
static const short kDetiler[] = {
    0x55, 0x48, 0x89, 0xe5,                                         /* push rbp; mov rbp, rsp */
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53,           /* push r15, r14, r13, r12, rbx */
    0x48, 0x83, 0xe4, 0xe0,                                         /* and rsp, -32 */
    0x48, 0x81, 0xec, CODE_ANY, 0x01, 0x00, 0x00,                   /* sub rsp, ... */
    0x4c, 0x8b, 0x3d, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY,       /* mov r15, [rip+...] */
    0x48, 0x85, 0xff,                                               /* test rdi, rdi */
    0x49, 0x8b, 0x07,                                               /* mov rax, [r15] */
    0x48, 0x89, 0x84, 0x24, CODE_ANY, 0x01, 0x00, 0x00,             /* mov [rsp+...], rax */
    0xb8, 0x00, 0x00, 0xd3, 0x80,                                   /* mov eax, invalid argument */
    0x0f, 0x84, CODE_ANY, 0x00, 0x00, 0x00,                         /* je return */
    0x49, 0x89, 0xf4,                                               /* mov r12, rsi */
    0x48, 0x85, 0xf6,                                               /* test rsi, rsi */
    0x0f, 0x84, CODE_ANY, 0x00, 0x00, 0x00,                         /* je return */
    0x49, 0x89, 0xd6,                                               /* mov r14, rdx */
    0x48, 0x85, 0xd2,                                               /* test rdx, rdx */
};
enum { kDetilerLength = sizeof(kDetiler) / sizeof(*kDetiler), kHookLength = 6, kCallLength = 5, kMaxCalls = 3 };

typedef struct {
    const char *build;
    uint32_t detiler;
    uint32_t calls[kMaxCalls]; /* the thumbnail encoder's; 0 ends the list */
} BuildSite;

static const BuildSite kBuilds[] = {
    {"CUSA19610-1.00", 0x4a7920, {0x801c5, 0x80336}},
    {"CUSA19610-1.01", 0x4a8e80, {0x80b65, 0x80cd6}},
    {"CUSA19610-1.02", 0x601090, {0x5b2cf8, 0x5b2e88, 0x5b2f08}},
    {"CUSA10602-1.00", 0x440090, {0x7dc55, 0x7ddc6}},
    {"CUSA10602-1.03", 0x4a70a0, {0x7ff55, 0x800c6}},
    {"CUSA10602-1.04", 0x5ff320, {0x5b0f88, 0x5b1118, 0x5b1198}},
    {"CUSA18093-1.00", 0x4b24f0, {0x82765, 0x828d6}},
};

typedef struct {
    uint32_t tile_mode, min_gpu_mode;
    uint32_t width, height, depth;
    uint32_t fragments;
    uint32_t pitch;
    uint32_t mip_level, array_slice, surface_flags;
    uint32_t bits_per_fragment;
} TilingParameters;

typedef struct {
    uint32_t left, top, front, right, bottom, back;
} SurfaceRegion;

static CaptureReadbackHandler read_back;

void capture_readback_set_handler(CaptureReadbackHandler handler) { read_back = handler; }

/* The encoder detiles the target in strips from the top: only a capture's first strip needs the pixels brought in. */
void GUEST_HOOK_ABI capture_readback_hook(GuestRegs *regs) {
    const TilingParameters *params = (const TilingParameters *)(uintptr_t)regs->rdx;
    const SurfaceRegion *region = (const SurfaceRegion *)(uintptr_t)regs->rcx;
    if (!read_back || !regs->rsi || !params || !region || region->left || region->top) return;
    const TsrGpuSurface surface = {(uintptr_t)regs->rsi, params->tile_mode, params->width, params->height,
                                   params->pitch, params->bits_per_fragment};
    read_back(&surface);
}

static CaptureReadbackLocate mismatch(char *why, size_t why_size, const char *format, ...) {
    if (why && why_size) {
        va_list args;
        va_start(args, format);
        vsnprintf(why, why_size, format, args);
        va_end(args);
    }
    return CAPTURE_READBACK_MISMATCH;
}

static CaptureReadbackLocate check_site(const uint8_t *image, uint64_t size, const BuildSite *known, uint32_t *site, char *why,
                                        size_t why_size) {
    if ((uint64_t)known->detiler + kDetilerLength > size)
        return mismatch(why, why_size, "detiler: outside the image");
    if (!code_signature_matches(image + known->detiler, kDetiler, kDetilerLength))
        return mismatch(why, why_size, "detiler at 0x%x: code differs", (unsigned)known->detiler);
    for (size_t i = 0; i < kMaxCalls && known->calls[i]; ++i) {
        const uint32_t call = known->calls[i];
        if ((uint64_t)call + kCallLength > size) return mismatch(why, why_size, "encoder call: outside the image");
        int32_t displacement;
        memcpy(&displacement, image + call + 1, 4);
        if (image[call] != 0xe8 || (int64_t)call + kCallLength + displacement != (int64_t)known->detiler)
            return mismatch(why, why_size, "encoder call at 0x%x: not to the detiler", (unsigned)call);
    }
    if (site) *site = known->detiler;
    return CAPTURE_READBACK_FOUND;
}

CaptureReadbackLocate capture_readback_locate(const uint8_t *image, uint64_t size, const char *build, uint32_t *site,
                                              char *why, size_t why_size) {
    if (why && why_size) why[0] = 0;
    for (size_t i = 0; build && i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (!strcmp(build, kBuilds[i].build)) return check_site(image, size, &kBuilds[i], site, why, why_size);
    }
    return CAPTURE_READBACK_UNKNOWN_BUILD;
}

/* The calls to `detiler` from outside the detiling library, where its functions call themselves and each other. */
static uint32_t find_encoder_calls(const uint8_t *image, uint64_t size, uint64_t detiler, BuildSite *found) {
    enum { LIBRARY_REACH = 0x1000 };
    uint32_t count = 0;
    for (uint64_t call = 0; call + kCallLength <= size; ++call) {
        if (image[call] != 0xe8) continue;
        int32_t displacement;
        memcpy(&displacement, image + call + 1, 4);
        if ((int64_t)call + kCallLength + displacement != (int64_t)detiler) continue;
        if (call + LIBRARY_REACH > detiler && call < detiler + LIBRARY_REACH) continue;
        if (count < kMaxCalls) found->calls[count] = (uint32_t)call;
        ++count;
    }
    return count;
}

static uint32_t known_point(const char *build, size_t point) {
    for (size_t i = 0; i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        if (!strcmp(build, kBuilds[i].build)) return !point ? kBuilds[i].detiler : point <= kMaxCalls ? kBuilds[i].calls[point - 1] : 0;
    }
    return 0;
}

static void survey_points(const uint8_t *image, uint64_t size, const BuildSite *found, uint32_t detilers, uint32_t calls,
                          uint32_t expected_calls, CodeSurvey *survey) {
    static const char kDetilerName[] = "surface detiler";
    static const char *const kCalls[kMaxCalls] = {"thumbnail encoder call 1", "thumbnail encoder call 2", "thumbnail encoder call 3"};
    survey->known = known_point;
    CodePoint *const detiler = code_survey_point(survey, kDetilerName, 1, detilers, found->detiler, kDetilerLength);
    code_survey_near(detiler, image, size, kDetiler, kDetilerLength, 0);
    for (uint32_t i = 0; i < kMaxCalls; ++i) {
        CodePoint *const call = code_survey_point(survey, kCalls[i], i < expected_calls, calls > kMaxCalls ? calls : i < calls,
                                                  found->calls[i], kCallLength);
        if (!detilers) call->needs = kDetilerName;
    }
}

void capture_readback_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey) {
    memset(survey, 0, sizeof(*survey));
    BuildSite found = {"", 0, {0}};
    uint32_t detilers = 0, calls = 0;
    for (uint64_t offset = 0; offset + kDetilerLength <= size; ++offset) {
        uint64_t next = 0;
        if (!code_signature_count(image + offset, size - offset, kDetiler, kDetilerLength, &next)) break;
        offset += next;
        BuildSite candidate = {"", (uint32_t)offset, {0}};
        const uint32_t callers = find_encoder_calls(image, size, offset, &candidate);
        if (!callers) continue;
        if (!detilers++) {
            found = candidate;
            calls = callers;
        }
    }
    code_survey_check(survey, "surface detiler", 1, detilers, found.detiler);
    if (!detilers) {
        survey_points(image, size, &found, 0, 0, 2, survey);
        return;
    }
    size_t like_calls = 0;
    for (size_t i = 0; i < sizeof(kBuilds) / sizeof(*kBuilds); ++i) {
        size_t known = 0;
        if (!code_reference(references, kBuilds[i].build)) continue;
        while (known < kMaxCalls && kBuilds[i].calls[known]) ++known;
        if (known != calls) continue;
        like_calls = known;
        code_survey_like(survey, kBuilds[i].build);
    }
    code_survey_check(survey, "thumbnail encoder calls", like_calls ? (uint32_t)like_calls : 2, calls, found.calls[0]);
    survey_points(image, size, &found, detilers, calls, like_calls ? (uint32_t)like_calls : 2, survey);
    if (detilers != 1) return;
    survey->validated = 1;
    check_site(image, size, &found, NULL, survey->problem, sizeof(survey->problem));
    code_survey_range(survey, found.detiler, kHookLength);
}

void capture_readback_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) { capture_readback_survey_with(image, size, NULL, survey); }

size_t capture_readback_stub_bytes(void) { return guest_hook_stub_size(); }

int capture_readback_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, uint8_t *stubs,
                             size_t stubs_size) {
    uint32_t site = 0;
    char why[160];
    switch (capture_readback_locate(image, size, build, &site, why, sizeof(why))) {
    case CAPTURE_READBACK_FOUND: break;
    case CAPTURE_READBACK_UNKNOWN_BUILD:
        printf("Save thumbnails: readback not installed: not a verified game build\n");
        return 0;
    case CAPTURE_READBACK_MISMATCH:
        printf("Save thumbnails: readback not installed: the code of %s is not the verified one (%s); new thumbnails will be black\n",
               build, why);
        return 0;
    }
    GuestHook hook = {"capture readback", site, kHookLength, {0}, capture_readback_hook};
    memcpy(hook.original, image + site, kHookLength);
    const GuestImageId id = {size, entry};
    size_t bad = 0;
    const GuestHookStatus status = guest_hooks_install(image, size, entry, &id, &hook, 1, stubs, stubs_size, &bad);
    if (status != GUEST_HOOK_OK) {
        printf("Save thumbnails: readback not installed: %s\n", guest_hook_status_text(status));
        return 0;
    }
    printf("Save thumbnails: readback hook installed at 0x%x\n", (unsigned)site);
    return 1;
}
