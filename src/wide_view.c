#include "wide_view.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "code_signature.h"

/* ------------------------------------------------------------- what the hooks do --- */

static const float kWidth = 1920, kHeight = 1080;

static struct {
    WideLayout layout;
    float shape;            /* of the render target */
    float across, down;     /* the original picture's share of it */
    float width, height;    /* the target in the interface's units */
    float (GUEST_HOOK_ABI *tangent)(float);
} view;

static void (*cover_handler)(int covered);
static atomic_int art_frames;

void wide_view_set_cover_handler(void (*handler)(int covered)) { cover_handler = handler; }

void wide_view_configure(const WideLayout *layout, int width, int height) {
    const float original = kWidth / kHeight;
    view.layout = *layout;
    view.shape = (float)width / (float)height;
    view.across = view.shape > original ? original / view.shape : 1;
    view.down = view.shape < original ? view.shape / original : 1;
    view.width = kWidth / view.across;
    view.height = kHeight / view.down;
    view.tangent = NULL;
    atomic_store(&art_frames, 0);
}

/* The game copies its arguments before it returns, on any of its threads. */
static float *argument(void) {
    enum { kArguments = 1024 };
    static _Alignas(64) float arguments[kArguments][16];
    static atomic_uint next;
    return arguments[atomic_fetch_add_explicit(&next, 1, memory_order_relaxed) % kArguments];
}

static uint64_t replaced_point(uint64_t point, float x, float y) {
    float *const copy = argument();
    memcpy(copy, (const void *)(uintptr_t)point, 8);
    copy[0] = x;
    copy[1] = y;
    return (uint64_t)(uintptr_t)copy;
}

static int near_ratio(float value, float wanted, float share) { return fabsf(value - wanted) <= wanted * share; }

/* The interface's projections span 1920 x 1080 around the centre. One with its origin in a corner copies a whole texture,
 * and a pass whose viewport has another shape renders a shadow or a picture of its own. */
void GUEST_HOOK_ABI wide_projection_hook(GuestRegs *regs) {
    float viewport[4], matrix[16];
    if (!regs->rdi || !regs->rsi) return;
    memcpy(viewport, (const uint8_t *)(uintptr_t)regs->rdi + view.layout.viewport, sizeof(viewport));
    memcpy(matrix, (const void *)(uintptr_t)regs->rsi, sizeof(matrix));
    if (!(viewport[2] > 0) || !(viewport[3] > 0) || !near_ratio(viewport[2] / viewport[3], view.shape, 0.01f)) return;
    if (matrix[0] == 0 || fabsf(matrix[12]) > 0.5f || fabsf(matrix[13]) > 0.5f) return;
    const float shape = fabsf(matrix[5] / matrix[0]);
    float across = 1, down = 1;
    if (near_ratio(shape, kWidth / kHeight, 0.002f)) {
        across = view.across;
        down = view.down;
    } else if (view.down < 1 && matrix[15] == 0 && near_ratio(shape, view.shape, 0.002f)) {
        across = down = view.down; /* the game keeps the height of the view; this keeps its width */
    }
    if (across == 1 && down == 1) return;
    for (int i = 0; i < 4; ++i) {
        matrix[4 * i] *= across;
        matrix[4 * i + 1] *= down;
    }
    float *const copy = argument();
    memcpy(copy, matrix, sizeof(matrix));
    regs->rsi = (uint64_t)(uintptr_t)copy;
}

static float reach(float at, float edge, float wanted) {
    if (at <= 0.5f - edge) return fminf(at, -wanted);
    if (at >= edge - 0.5f) return fmaxf(at, wanted);
    return at;
}

/* Fades, flashes and film bars: what spans the original width spans the new one. */
static void widen(uint64_t *const points[], int count) {
    float at[4][2], low = INFINITY, high = -INFINITY;
    for (int i = 0; i < count; ++i) {
        if (!*points[i]) return;
        memcpy(at[i], (const void *)(uintptr_t)*points[i], sizeof(at[i]));
        low = fminf(low, at[i][0]);
        high = fmaxf(high, at[i][0]);
    }
    if (low > 0.5f - kWidth / 2 || high < kWidth / 2 - 0.5f) return;
    for (int i = 0; i < count; ++i) {
        *points[i] = replaced_point(*points[i], reach(at[i][0], kWidth / 2, view.width / 2),
                                    reach(at[i][1], kHeight / 2, view.height / 2));
    }
}

void GUEST_HOOK_ABI wide_fill_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx};
    widen(points, 2);
}

void GUEST_HOOK_ABI wide_gradient_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx, &regs->rcx, &regs->r8};
    widen(points, 4);
}

void GUEST_HOOK_ABI wide_copy_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx};
    for (int i = 0; i < 2; ++i) {
        float at[2];
        if (!*points[i]) continue;
        memcpy(at, (const void *)(uintptr_t)*points[i], sizeof(at));
        *points[i] = replaced_point(*points[i], at[0] / view.across, at[1] / view.down);
    }
}

/* Two frames: the picture is drawn into one frame while the one before it is recorded. */
void GUEST_HOOK_ABI wide_art_hook(GuestRegs *regs) {
    (void)regs;
    atomic_store(&art_frames, 2);
}

static uint64_t word(const uint8_t *at) {
    uint64_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static int has_commands(const uint8_t *pass) {
    enum { kQueue = 0x20 };
    uint32_t index;
    memcpy(&index, pass + view.layout.frame_index, sizeof(index));
    const uint8_t *const queues = pass + view.layout.frame + (~index & 1) * view.layout.frame_size + view.layout.queue;
    const uint8_t *const end = (const uint8_t *)(uintptr_t)word(queues + 8);
    for (const uint8_t *at = (const uint8_t *)(uintptr_t)word(queues); at && at + kQueue <= end; at += kQueue) {
        if (word(at + 8) != word(at + 16)) return 1;
    }
    return 0;
}

/* The passes that show the world, from the first one of the build. */
static const uint32_t kWorldPasses = 0x6ffff;

void GUEST_HOOK_ABI wide_passes_hook(GuestRegs *regs) {
    if (!regs->rdx || !cover_handler) return;
    const uint8_t *const list = (const uint8_t *)(uintptr_t)regs->rdx;
    const uint8_t *const first = (const uint8_t *)(uintptr_t)word(list + 8);
    const uint64_t count = first ? (word(list + 16) - word(list + 8)) / view.layout.pass_size : 0;
    int world = 0;
    for (uint32_t left = kWorldPasses; left && !world; left &= left - 1) {
        const uint32_t id = view.layout.first_world_pass + (uint32_t)__builtin_ctz(left);
        world = id < count && has_commands(first + (uint64_t)id * view.layout.pass_size);
    }
    const int art = atomic_load(&art_frames);
    if (art > 0) atomic_store(&art_frames, art - 1);
    cover_handler(!world || art > 0);
}

static float low_float(const uint8_t *xmm) {
    float value;
    memcpy(&value, xmm, sizeof(value));
    return value;
}

static void set_low_float(uint8_t *xmm, float value) { memcpy(xmm, &value, sizeof(value)); }

void GUEST_HOOK_ABI wide_marker_hook(GuestRegs *regs) {
    set_low_float(regs->xmm[2], low_float(regs->xmm[2]) + (view.width - kWidth) / 2);
    set_low_float(regs->xmm[3], low_float(regs->xmm[3]) + (view.height - kHeight) / 2);
}

void GUEST_HOOK_ABI wide_limit_hook(GuestRegs *regs) {
    if (view.down == 1 || !view.tangent) return;
    set_low_float(regs->xmm[0], view.tangent(low_float(regs->xmm[0])) / view.down);
    regs->skip = 1;
}

/* ---------------------------------------------------------------------- the code --- */

typedef struct {
    const WideLayout layout;
    const char *code[WIDE_SITE_COUNT];
} CodeForm;

/* USA 1.02 and Japan 1.04. */
static const CodeForm kLater = {
    {0xb90, 0x280, 0x3c0, 0x3e0, 0xb80, 0x3c0, 0xb},
    {"[554889e55350]c5fa10064889fbc5fa118780000000",
     "[554889e54157]415641554154534883ec184189fcbf60000000",
     "[554889e54157]415641554154534883ec184c8b6d10897dd4bf60000000",
     "[554889e54156]53488b5a084c8b7210",
     "41566a00[e8????????]4883c4204885c0",
     "6a00[e8????????]4883c4204885c07412",
     "6a006a0141556a00[e8????????]4883c420",
     "6a006a004156488d459050[e8????????]",
     "6a005350[e8????????]4883c4204885c0",
     "[e8????????]4883c4204885c0740780884001000003c5fa1045c0",
     "[e8????????]4883c4204885c0740780884001000003498b07",
     NULL,
     "[e8????????]84c00f84????????31c04383bc3dac01000001",
     "c5fa114ddc[e8????????]c5782855c0488d05",
     "c5b2596804c5aa59c8[c5f25e35????????]",
     "[c5fa100d????????]c5fa1145acc5f25ec0",
     "[c5fb120d????????]c5fb1045b8c5f8101d",
     "[c5f8101d????????]c5f8c2d101c5e05dc0",
     "[c5fa1005????????]c5fa5ec1c5fa5805",
     "89458c0f84????????[c5fa101d????????]c5fa16c2",
     "c5fa115da8[c5fa101d????????]c5fa59c0",
     "c5ea2ac0c5f259c0[c5fb120d????????]",
     "c5fa1145c4[c5fa1005????????]c5fa100d",
     "c5fa1145c4c5fa1005????????[c5fa100d????????]",
     "[c5fa1005????????]c5fa100d????????e8????????bf23060000",
     "[c5fa100d????????]e8????????bf23060000c5fa1145c8",
     "bf22060000e8????????[c5fa1005????????]c5fa100d",
     "bf22060000e8????????c5fa1005????????[c5fa100d????????]",
     "[c5fa1005????????]c5fa100d????????e8????????c5f828c8",
     "[c5fa100d????????]e8????????c5f828c8c5fa1045d4"}};

#define LIMIT_SHAPE_USA "c57a104ddcc5aa59c8[c5f25e2d????????]"
#define LIMIT_SHAPE_FIRST "[c5f25e2d????????]c5fa1045dc8b4808"
#define EARLIER_CODE(limit_shape) \
    {"[554889e55350]8b064889fbc5f857c0", \
     "[554889e54157]415641554154534883ec184c894dc84c8945d04989cd", \
     "[554889e54157]415641554154534883ec184d89ce4c8945c84989cc4989d54989f7897dd4e8????????be600000004889c7e8??" \
     "??????488d0d????????4889c34885db8b018b4904894310894b14894328894b2c894340894b44894358894b5c0f84????????49" \
     "8b17", \
     "[554889e54156]53488b5a084c8b7210", \
     "6a006a0241576a00[e8????????]4883c420", \
     "6a00[e8????????]4883c4204885c0740f", \
     "41546a00[e8????????]4883c4204885c0", \
     "[e8????????]4883c4204885c00f84????????bf????0000", \
     "6a006a00504152[e8????????]4883c420", \
     "506a00[e8????????]4883c4204885c00f84", \
     "[e8????????]4883c4204885c0740780883001000003c5fa1045b8", \
     "[e8????????]4883c4204885c0740780883001000003498b07", \
     "[e8????????]84c00f84????????31f64383bc??ac01000001", \
     "c5fa114ddc[e8????????]c5??2855c0488d05", \
     limit_shape, \
     "[c5fa100d????????]c5fa1145acc5f25ec0", \
     "[c5fb120d????????]c5fb1045b8c5f8101d", \
     "[c5f8101d????????]c5f8c2d101c5e05dc0", \
     "[c5fa1005????????]c5fa5ec1c5fa5805", \
     "4c8d35????????[c5fa101d????????]c5fa16c231c0", \
     "c5fa59c0c5fa114584[c5fa1005????????]", \
     "[c5fb1215????????]c5f8284d80c5fb1245a0", \
     "c5fa1145c4[c5fa1005????????]c5fa100d", \
     "c5fa1145c4c5fa1005????????[c5fa100d????????]", \
     "[c5fa1005????????]c5fa100d????????e8????????bf??050000", \
     "[c5fa100d????????]e8????????bf??050000c5fa1145c8", \
     "0f1f00bf??050000e8????????[c5fa1005????????]", \
     "bf??050000e8????????c5fa1005????????[c5fa100d????????]", \
     "[c5fa1005????????]c5fa100d????????e8????????c5f828c8", \
     "[c5fa100d????????]e8????????c5f828c8c5fa1045d4"}

static const CodeForm kEarlier = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x308, 0xb}, EARLIER_CODE(LIMIT_SHAPE_USA)};
static const CodeForm kAsia = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x308, 0xb}, EARLIER_CODE(LIMIT_SHAPE_FIRST)};
static const CodeForm kJapan100 = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x308, 0xa}, EARLIER_CODE(LIMIT_SHAPE_FIRST)};

typedef struct {
    const char *build;
    const CodeForm *form;
    uint32_t textured, marker; /* what the copies, the illustrations and the marker's place call */
    uint32_t offsets[WIDE_SITE_COUNT];
} BuildSites;

static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", &kEarlier, 0x65ad00, 0x17b00,
     {0x67bf50, 0x65ab40, 0x6595b0, 0x61da60, 0xd350, 0xebe6, 0xef00, 0x1194b, 0x2a33b, 0x391d3c, 0x391e35, 0x391f14,
      0x2dbcf5, 0x3dbe56, 0x3dbe78, 0x10eff, 0x10f79, 0x10f86, 0x10fce, 0x10ff8, 0x11046, 0x11e1a, 0x3796b0, 0x3796b8,
      0x3796ca, 0x3796d2, 0x379f7a, 0x379f82, 0x379f94, 0x379f9c}},
    {"CUSA19610-1.01", &kEarlier, 0x65cf40, 0x17b00,
     {0x67e190, 0x65cd80, 0x65b7f0, 0x61f050, 0xd350, 0xebe6, 0xef00, 0x1194b, 0x2a3eb, 0x39310c, 0x393205, 0x3932e4,
      0x2dc695, 0x3dd3b6, 0x3dd3d8, 0x10eff, 0x10f79, 0x10f86, 0x10fce, 0x10ff8, 0x11046, 0x11e1a, 0x37a040, 0x37a048,
      0x37a05a, 0x37a062, 0x37a90a, 0x37a912, 0x37a924, 0x37a92c}},
    {"CUSA19610-1.02", &kLater, 0x5927a0, 0x19c20,
     {0x5b79f0, 0x592600, 0x590fd0, 0x552c90, 0xe9fe, 0x10836, 0x10c6b, 0x1361f, 0x2c882, 0x34d066, 0x34d12d, 0, 0x299a2a,
      0x395e76, 0x395ea6, 0x12bbf, 0x12c39, 0x12c46, 0x12c8e, 0x12cb1, 0x12cfd, 0x13a2e, 0x334855, 0x33485d, 0x33486f,
      0x334877, 0x334fea, 0x334ff2, 0x335004, 0x33500c}},
    {"CUSA10602-1.00", &kJapan100, 0x5ee7d0, 0x17930,
     {0x60eb00, 0x5ee610, 0x5ed070, 0x5b1800, 0xd13b, 0xe9f6, 0xed10, 0x11760, 0x2a1fb, 0x32c88c, 0x32c985, 0x32ca64,
      0x27430a, 0x3731e6, 0x373203, 0x10d0f, 0x10d89, 0x10d96, 0x10dde, 0x10e08, 0x10e56, 0x11c3a, 0x314a40, 0x314a48,
      0x314a5a, 0x314a62, 0x3152ea, 0x3152f2, 0x315304, 0x31530c}},
    {"CUSA10602-1.03", &kEarlier, 0x65b310, 0x17ac0,
     {0x67c630, 0x65b150, 0x659bc0, 0x61d290, 0xd350, 0xebe6, 0xef00, 0x1190b, 0x2a08b, 0x39210c, 0x392205, 0x3922e4,
      0x2dbe55, 0x3db5d6, 0x3db5f8, 0x10ebf, 0x10f39, 0x10f46, 0x10f8e, 0x10fb8, 0x11006, 0x11dda, 0x3794c0, 0x3794c8,
      0x3794da, 0x3794e2, 0x379d8a, 0x379d92, 0x379da4, 0x379dac}},
    {"CUSA10602-1.04", &kLater, 0x590a30, 0x19c20,
     {0x5b5c80, 0x590890, 0x58f260, 0x550f20, 0xe9fe, 0x10836, 0x10c6b, 0x1361f, 0x2c552, 0x34c0e6, 0x34c1ad, 0, 0x29956a,
      0x394106, 0x394136, 0x12bbf, 0x12c39, 0x12c46, 0x12c8e, 0x12cb1, 0x12cfd, 0x13a2e, 0x333f65, 0x333f6d, 0x333f7f,
      0x333f87, 0x3346fa, 0x334702, 0x334714, 0x33471c}},
    {"CUSA18093-1.00", &kAsia, 0x660b90, 0x17d20,
     {0x6813f0, 0x6609d0, 0x65f430, 0x623ce0, 0xd52b, 0xede6, 0xf100, 0x11b50, 0x2a66b, 0x39de0c, 0x39df05, 0x39dfe4,
      0x2e4fca, 0x3e55f6, 0x3e5613, 0x110ff, 0x11179, 0x11186, 0x111ce, 0x111f8, 0x11246, 0x1202a, 0x3855c0, 0x3855c8,
      0x3855da, 0x3855e2, 0x385e6a, 0x385e72, 0x385e84, 0x385e8c}},
};
enum { kBuildCount = sizeof(kBuilds) / sizeof(*kBuilds), kConstantCount = WIDE_SITE_COUNT - WIDE_SITE_FIRST_CONSTANT };

static const struct {
    const char *name;
    GuestHookHandler handler;
} kHooks[WIDE_SITE_FIRST_CONSTANT] = {
    {"projection", wide_projection_hook},
    {"fill", wide_fill_hook},
    {"gradient", wide_gradient_hook},
    {"render passes", wide_passes_hook},
    {"screen copy 1", wide_copy_hook},
    {"screen copy 2", wide_copy_hook},
    {"screen copy 3", wide_copy_hook},
    {"screen copy 4", wide_copy_hook},
    {"screen copy 5", wide_copy_hook},
    {"illustration 1", wide_art_hook},
    {"illustration 2", wide_art_hook},
    {"illustration 3", wide_art_hook},
    {"marker", wide_marker_hook},
    {"camera limit angle", wide_limit_hook},
};

static const struct {
    const char *name;
    int count;
    float value[4];
} kConstants[kConstantCount] = {
    {"camera limit shape", 1, {0.5625f}},
    {"transition rows", 1, {1080}},
    {"transition start, lower limit", 2, {-960, -540}},
    {"transition start, upper limit", 4, {960, 540, 0, 0}},
    {"transition columns", 1, {1920}},
    {"transition top", 1, {-540}},
    {"transition left", 1, {-960}},
    {"transition texture", 2, {1920, 1080}},
    {"cloud 1 left", 1, {-960}},
    {"cloud 1 right", 1, {960}},
    {"cloud 1 top", 1, {-540}},
    {"cloud 1 bottom", 1, {540}},
    {"cloud 2 left", 1, {-960}},
    {"cloud 2 right", 1, {960}},
    {"cloud 2 top", 1, {-540}},
    {"cloud 2 bottom", 1, {540}},
};

static float adjusted(float value) {
    const float size = fabsf(value);
    if (value == 0.5625f) return 1 / view.shape;
    if (size == 960 || size == 1920) return value / view.across;
    if (size == 540 || size == 1080) return value / view.down;
    return value;
}

const char *wide_site_name(WideSite site) {
    if ((unsigned)site >= WIDE_SITE_COUNT) return "";
    return site < WIDE_SITE_FIRST_CONSTANT ? kHooks[site].name : kConstants[site - WIDE_SITE_FIRST_CONSTANT].name;
}

static const BuildSites *sites_of(const char *build) {
    for (size_t i = 0; build && i < kBuildCount; ++i) {
        if (!strcmp(build, kBuilds[i].build)) return &kBuilds[i];
    }
    return NULL;
}

int wide_view_known(const char *build) { return sites_of(build) != NULL; }

int wide_view_site_count(const char *build) {
    const BuildSites *known = sites_of(build);
    int count = 0;
    for (unsigned site = 0; known && site < WIDE_SITE_COUNT; ++site) count += known->offsets[site] != 0;
    return count;
}

const WideLayout *wide_view_layout(const char *build) {
    const BuildSites *known = sites_of(build);
    return known ? &known->form->layout : NULL;
}

const char *wide_site_code(const char *build, WideSite site) {
    const BuildSites *known = sites_of(build);
    return known && (unsigned)site < WIDE_SITE_COUNT ? known->form->code[site] : NULL;
}

enum { kMostCode = 112 };

typedef struct {
    short code[kMostCode];
    size_t length, site, site_length;
    uint32_t found, first; /* how often in the image, and the site's offset in the first one */
} Pattern;

static int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static void read_pattern(const char *text, Pattern *pattern) {
    memset(pattern, 0, sizeof(*pattern));
    while (text && *text && pattern->length < kMostCode) {
        if (*text == '[') pattern->site = pattern->length;
        if (*text == ']') pattern->site_length = pattern->length - pattern->site;
        if (*text == '[' || *text == ']') {
            ++text;
            continue;
        }
        pattern->code[pattern->length++] = *text == '?' ? CODE_ANY : (short)(digit(text[0]) << 4 | digit(text[1]));
        text += 2;
    }
}

static void find_patterns(const uint8_t *image, uint64_t size, const CodeForm *form, Pattern patterns[WIDE_SITE_COUNT]) {
    uint32_t starting[256] = {0};
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        read_pattern(form->code[site], &patterns[site]);
        if (patterns[site].length) starting[(uint8_t)patterns[site].code[0]] |= 1u << site;
    }
    for (uint64_t at = 0; at < size; ++at) {
        for (uint32_t left = starting[image[at]]; left; left &= left - 1) {
            Pattern *pattern = &patterns[__builtin_ctz(left)];
            if (pattern->length > size - at || !code_signature_matches(image + at, pattern->code, pattern->length)) continue;
            if (!pattern->found++) pattern->first = (uint32_t)(at + pattern->site);
        }
    }
}

/* Where the four bytes before `end` lead. */
static int64_t relative(const uint8_t *image, uint32_t end) {
    int32_t displacement;
    memcpy(&displacement, image + end - 4, 4);
    return (int64_t)end + displacement;
}

/* What a place calls or reads, apart from its instructions. NULL when it is as expected. */
static const char *meaning_problem(const uint8_t *image, uint64_t size, unsigned site, uint32_t end, int64_t textured,
                                   int64_t marker) {
    const int64_t target = relative(image, end);
    if (site >= WIDE_SITE_FIRST_CONSTANT) {
        const size_t bytes = (size_t)kConstants[site - WIDE_SITE_FIRST_CONSTANT].count * sizeof(float);
        if (target < 0 || (uint64_t)target + bytes > size) return "reads outside the image";
        return memcmp(image + target, kConstants[site - WIDE_SITE_FIRST_CONSTANT].value, bytes) ? "reads another constant" : NULL;
    }
    if (site < WIDE_SITE_COPY_0) return NULL;
    if (target < 0 || (uint64_t)target >= size) return "calls outside the image";
    const int64_t wanted = site == WIDE_SITE_MARKER ? marker : site == WIDE_SITE_LIMIT_FOV ? target : textured;
    return target == wanted ? NULL : "calls another function";
}

WideViewLocate wide_view_locate(const uint8_t *image, uint64_t size, const char *build, WideSiteFound sites[WIDE_SITE_COUNT],
                                char *why, size_t why_size) {
    WideSiteFound scratch[WIDE_SITE_COUNT];
    if (!sites) sites = scratch;
    memset(sites, 0, sizeof(*sites) * WIDE_SITE_COUNT);
    if (why && why_size) why[0] = 0;
    const BuildSites *known = sites_of(build);
    if (!known) return WIDE_VIEW_UNKNOWN_BUILD;
    Pattern patterns[WIDE_SITE_COUNT];
    find_patterns(image, size, known->form, patterns);
    WideViewLocate result = WIDE_VIEW_FOUND;
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        const Pattern *pattern = &patterns[site];
        const uint32_t offset = known->offsets[site];
        if (!pattern->length) {
            sites[site].right = 1;
            continue;
        }
        const char *problem = pattern->found > 1         ? "code found more than once"
                              : !pattern->found          ? "code differs"
                              : pattern->first != offset ? "code moved"
                                                         : NULL;
        if (!problem) {
            problem = meaning_problem(image, size, site, offset + (uint32_t)pattern->site_length, known->textured, known->marker);
        }
        sites[site] = (WideSiteFound){offset, (uint8_t)pattern->site_length, !problem};
        if (!problem || result == WIDE_VIEW_MISMATCH) continue;
        result = WIDE_VIEW_MISMATCH;
        if (why && why_size) snprintf(why, why_size, "%s at 0x%x: %s", wide_site_name((WideSite)site), (unsigned)offset, problem);
    }
    return result;
}

void wide_view_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) {
    static const struct {
        const char *name;
        unsigned first, count;
    } kGroups[] = {{"projection", WIDE_SITE_PROJECTION, 1},   {"screen fills", WIDE_SITE_FILL, 2},
                   {"render passes", WIDE_SITE_PASSES, 1},    {"screen copies", WIDE_SITE_COPY_0, 5},
                   {"illustrations", WIDE_SITE_ART_0, 3},     {"markers", WIDE_SITE_MARKER, 1},
                   {"camera limits", WIDE_SITE_LIMIT_FOV, 2}, {"transitions", WIDE_SITE_TILE_ROWS, 15}};
    static const CodeForm *const kForms[] = {&kLater, &kEarlier, &kAsia, &kJapan100};
    memset(survey, 0, sizeof(*survey));
    Pattern best[WIDE_SITE_COUNT], tried[WIDE_SITE_COUNT];
    const CodeForm *form = NULL;
    unsigned most = 0;
    for (size_t i = 0; i < sizeof(kForms) / sizeof(*kForms); ++i) {
        unsigned right = 0;
        find_patterns(image, size, kForms[i], tried);
        for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) right += tried[site].found == 1 || !tried[site].length;
        if (form && right <= most) continue;
        form = kForms[i];
        most = right;
        memcpy(best, tried, sizeof(best));
    }
    for (size_t group = 0; group < sizeof(kGroups) / sizeof(*kGroups); ++group) {
        uint32_t expected = 0, found = 0, offset = 0;
        int complete = 1;
        for (unsigned site = kGroups[group].first; site < kGroups[group].first + kGroups[group].count; ++site) {
            if (!best[site].length) continue;
            ++expected;
            found += best[site].found;
            complete = complete && best[site].found;
            if (best[site].found && !offset) offset = best[site].first;
        }
        if (!complete && found >= expected) found = expected - 1;
        code_survey_check(survey, kGroups[group].name, expected, found, offset);
    }
    if (most != WIDE_SITE_COUNT) return;
    survey->validated = 1;
    for (size_t i = 0; i < kBuildCount; ++i) {
        if (kBuilds[i].form == form) code_survey_like(survey, kBuilds[i].build);
    }
    const int64_t textured = relative(image, best[WIDE_SITE_COPY_0].first + (uint32_t)best[WIDE_SITE_COPY_0].site_length);
    const int64_t marker = relative(image, best[WIDE_SITE_MARKER].first + (uint32_t)best[WIDE_SITE_MARKER].site_length);
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        if (!best[site].length) continue;
        code_survey_range(survey, best[site].first, (uint32_t)best[site].site_length);
        const char *problem =
            meaning_problem(image, size, site, best[site].first + (uint32_t)best[site].site_length, textured, marker);
        if (problem && !survey->problem[0])
            snprintf(survey->problem, sizeof(survey->problem), "%s: %s", wide_site_name((WideSite)site), problem);
    }
}

/* ----------------------------------------------------------------- installation --- */

enum { kSlot = 16 };

static struct {
    const uint8_t *image;
    size_t count;
    struct {
        uint32_t offset;
        uint8_t length, original[GUEST_HOOK_MAX_LENGTH];
    } sites[WIDE_SITE_COUNT];
} installed;

size_t wide_view_stub_bytes(void) { return WIDE_SITE_FIRST_CONSTANT * guest_hook_stub_size() + kConstantCount * kSlot; }

static int refuse(char *why, size_t why_size, const char *reason) {
    if (why && why_size && reason) snprintf(why, why_size, "%s", reason);
    return 0;
}

int wide_view_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, int width, int height, uint8_t *stubs,
                      size_t stubs_size, char *why, size_t why_size) {
    WideSiteFound sites[WIDE_SITE_COUNT];
    if (width <= 0 || height <= 0) return refuse(why, why_size, "no render target size");
    const WideViewLocate located = wide_view_locate(image, size, build, sites, why, why_size);
    if (located == WIDE_VIEW_UNKNOWN_BUILD) return refuse(why, why_size, "not a verified game build");
    if (located != WIDE_VIEW_FOUND) return 0;
    if (stubs_size < wide_view_stub_bytes()) return refuse(why, why_size, "no room for the hooks");

    uint8_t *const slots = stubs + WIDE_SITE_FIRST_CONSTANT * guest_hook_stub_size();
    int32_t displacements[kConstantCount];
    for (unsigned i = 0; i < kConstantCount; ++i) {
        const WideSiteFound *site = &sites[WIDE_SITE_FIRST_CONSTANT + i];
        const int64_t distance = (int64_t)(intptr_t)(slots + i * kSlot) - (int64_t)(intptr_t)(image + site->offset + site->length);
        if (distance > INT32_MAX || distance < INT32_MIN) return refuse(why, why_size, "the constants are too far from the code");
        displacements[i] = (int32_t)distance;
    }

    GuestHook hooks[WIDE_SITE_FIRST_CONSTANT];
    size_t count = 0;
    memset(&installed, 0, sizeof(installed));
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        if (!sites[site].offset) continue;
        installed.sites[installed.count].offset = sites[site].offset;
        installed.sites[installed.count].length = sites[site].length;
        memcpy(installed.sites[installed.count++].original, image + sites[site].offset, sites[site].length);
        if (site >= WIDE_SITE_FIRST_CONSTANT) continue;
        hooks[count] = (GuestHook){kHooks[site].name, sites[site].offset, sites[site].length, {0}, kHooks[site].handler};
        memcpy(hooks[count++].original, image + sites[site].offset, sites[site].length);
    }
    const int64_t tangent = relative(image, sites[WIDE_SITE_LIMIT_FOV].offset + sites[WIDE_SITE_LIMIT_FOV].length);
    const GuestImageId id = {size, entry};
    size_t bad = 0;
    const GuestHookStatus status = guest_hooks_install(image, size, entry, &id, hooks, count, stubs,
                                                       WIDE_SITE_FIRST_CONSTANT * guest_hook_stub_size(), &bad);
    if (status != GUEST_HOOK_OK) {
        if (why && why_size) snprintf(why, why_size, "%s: %s", hooks[bad].name, guest_hook_status_text(status));
        return 0;
    }
    installed.image = image;
    wide_view_configure(wide_view_layout(build), width, height);
    view.tangent = (float (GUEST_HOOK_ABI *)(float))(uintptr_t)(image + tangent);
    for (unsigned i = 0; i < kConstantCount; ++i) {
        const WideSiteFound *site = &sites[WIDE_SITE_FIRST_CONSTANT + i];
        float slot[kSlot / sizeof(float)] = {0};
        for (int n = 0; n < kConstants[i].count; ++n) slot[n] = adjusted(kConstants[i].value[n]);
        memcpy(slots + i * kSlot, slot, kSlot);
        memcpy(image + site->offset + site->length - 4, &displacements[i], 4);
    }
    return 1;
}

void wide_view_remove(uint8_t *image) {
    if (!image || installed.image != image) return;
    for (size_t i = 0; i < installed.count; ++i) {
        memcpy(image + installed.sites[i].offset, installed.sites[i].original, installed.sites[i].length);
    }
    memset(&installed, 0, sizeof(installed));
}
