#include "guest_hook.h"
#include "wide_defects.h"

static GuestHookStatus install_defective(uint8_t *image, uint64_t size, uint64_t entry, const GuestImageId *id, const GuestHook *hooks,
                                         size_t count, uint8_t *stubs, size_t stubs_size, size_t *bad);

#define guest_hooks_install install_defective
#define wide_view_install sound_install
#include "../../src/wide_view.c"
#undef guest_hooks_install
#undef wide_view_install

WideDefect wide_defect;

static void GUEST_HOOK_ABI defective_projection(GuestRegs *regs) {
    const uint64_t given = regs->rsi;
    wide_projection_hook(regs);
    const int canvas = is_canvas(regs->rdi);
    if (wide_defect == WIDE_HUD_STRETCHED && canvas) regs->rsi = given;
    const float share = wide_defect == WIDE_VIEWPORT_169 && !canvas       ? view.across
                        : wide_defect == WIDE_PRESENTER_STRETCH && !canvas ? 1 / view.across
                        : wide_defect == WIDE_HUD_ZOOMED && canvas         ? 1 / view.across
                                                                           : 1;
    const float taller = wide_defect == WIDE_VERTICAL_FOV && !canvas ? 1.2f : 1;
    const float nearer = wide_defect == WIDE_CAMERA_MOVED && !canvas ? 300 : 0;
    float matrix[16], viewport[4];
    memcpy(matrix, (const void *)(uintptr_t)regs->rsi, sizeof(matrix));
    memcpy(viewport, (const uint8_t *)(uintptr_t)regs->rdi + view.layout.viewport, sizeof(viewport));
    if ((share == 1 && taller == 1 && nearer == 0) || !near_ratio(viewport[2] / viewport[3], view.shape, 0.01f)) return;
    for (int i = 0; i < 4; ++i) {
        matrix[4 * i] *= share;
        if (canvas) matrix[4 * i + 1] *= share;
        matrix[4 * i + 1] *= taller;
    }
    for (int i = 0; i < 4; ++i) matrix[12 + i] += nearer * matrix[8 + i];
    float *const copy = argument();
    memcpy(copy, matrix, sizeof(matrix));
    regs->rsi = (uint64_t)(uintptr_t)copy;
}

static void GUEST_HOOK_ABI defective_fill(GuestRegs *regs) {
    if (wide_defect == WIDE_NO_PASSES_YET && word((const uint8_t *)(uintptr_t)atomic_load(&pass_list) + 8))
        note_filled(pass_of(atomic_load(&pass_list), (uint32_t)regs->rdi), kAll);
    if (wide_defect != WIDE_FADE_169) wide_fill_hook(regs);
}

static void GUEST_HOOK_ABI defective_marker(GuestRegs *regs) {
    if (wide_defect != WIDE_MARKERS_169) wide_marker_hook(regs);
}

static void GUEST_HOOK_ABI defective_copy(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx};
    wide_copy_hook(regs);
    for (int i = 0; wide_defect == WIDE_COPY_CROP && i < 2; ++i) {
        float *const at = (float *)(uintptr_t)*points[i];
        if (at) at[1] /= view.across;
    }
}

static float first_kept; /* below 0 until a frame was told */
static int title_seen;

static void keep_first(float kept) {
    if (first_kept < 0) first_kept = kept;
}

static void GUEST_HOOK_ABI defective_passes(GuestRegs *regs) {
    void (*const told)(float) = cover_handler;
    const uint32_t queue = view.layout.queue;
    if (wide_defect == WIDE_NEVER_RECORDED) return;
    if (wide_defect == WIDE_KEEPS_TITLE) {
        title_seen |= atomic_load(&titled[0]) | atomic_load(&titled[1]);
        atomic_store(&titled[0], title_seen), atomic_store(&titled[1], title_seen);
    }
    if (wide_defect == WIDE_WRONG_QUEUE) view.layout.queue += 8;
    if (wide_defect == WIDE_KEEPS_FIRST_FRAME) cover_handler = keep_first;
    wide_passes_hook(regs);
    cover_handler = told;
    view.layout.queue = queue;
    if (wide_defect == WIDE_SCISSOR_169) cover_handler(kWidth / kHeight);
    if (wide_defect == WIDE_NEVER_COVERED) cover_handler(0);
    if (wide_defect == WIDE_KEEPS_FIRST_FRAME && first_kept >= 0) cover_handler(first_kept);
}

/* Session 083 read the parts of what it took for the sprite file. */
static int names_a_title(const uint8_t *file) {
    const uint64_t parts = word(file + 0xf8);
    return parts && !memcmp((const void *)(uintptr_t)(parts + 0x10), "title_0", 7);
}

static void move_layer(const Layer *layer, float up) {
    float matrix[16];
    memcpy(matrix, layer->matrix, sizeof(matrix));
    matrix[13] += up;
    memcpy(layer->matrix, matrix, sizeof(matrix));
}

static void resize_layer(const Layer *layer, float across, float up) {
    float matrix[16];
    memcpy(matrix, layer->matrix, sizeof(matrix));
    for (int row = 0; row < 4; ++row) {
        matrix[4 * row] *= across;
        matrix[4 * row + 1] *= up;
    }
    memcpy(layer->matrix, matrix, sizeof(matrix));
}

static void GUEST_HOOK_ABI defective_layer(GuestRegs *regs) {
    Layer layer;
    WideLayerOutcome why;
    float before[16], after[16];
    if (!regs->r12 || !is_canvas(regs->rcx) || !read_layer((uint8_t *)(uintptr_t)regs->r12, &layer, &why)) return;
    if (wide_defect == WIDE_KEYFRAME_AS_FILE) {
        const uint8_t *const fields = (const uint8_t *)(uintptr_t)regs->r12 + view.layout.command_bounds;
        layer.file = (const uint8_t *)(uintptr_t)word(fields + 0x28);
        if (names_a_title(layer.file)) return;
    }
    if (wide_defect == WIDE_OTHER_BAD_POINTER) {
        layer.file = (const uint8_t *)(uintptr_t)0x8000000000000100u;
        if (names_a_title(layer.file)) return;
    }
    const LayerSprites sprites = sprites_of(&layer);
    const int flat = sprites.plain == sprites.count;
    Growth how;
    const int grows = growth(&layer, &how), picture = (!flat || sprites.masked) && grows && how.whole;
    memcpy(before, layer.matrix, sizeof(before));
    uint8_t *const alpha = (uint8_t *)(uintptr_t)regs->r12 + view.layout.command_bounds - kOpacityBefore;
    const uint8_t own = *alpha;
    if (wide_defect == WIDE_OPACITY_OF_NEIGHBOUR) *alpha = alpha[1];
    wide_layer_hook(regs);
    *alpha = own;
    memcpy(after, layer.matrix, sizeof(after));
    const float needed = fmaxf(1 / view.across, 1 / view.down);
    if (wide_defect == WIDE_PANEL_OPEN) atomic_store(&closed[0], 0), atomic_store(&closed[1], 0);
    if (wide_defect == WIDE_LIGHT_169 && flat && grows && !how.whole) {
        memcpy(layer.matrix, before, sizeof(before));
    } else if (wide_defect == WIDE_LIGHT_FROM_MIDDLE && flat && grows && how.beside) {
        memcpy(layer.matrix, before, sizeof(before));
        resize_layer(&layer, needed, 1);
    } else if (wide_defect == WIDE_FRAME_169 && flat && sprites.count > 1) {
        memcpy(layer.matrix, before, sizeof(before));
    } else if (wide_defect == WIDE_STRETCHED && picture) {
        resize_layer(&layer, needed, 1);
    } else if (wide_defect == WIDE_PICTURE_ZOOM_084 && picture) {
        const float zoom = fminf(needed * 1.001f, 1.36f);
        resize_layer(&layer, zoom, zoom);
    } else if (wide_defect == WIDE_PICTURE_ZOOM_136 && picture) {
        resize_layer(&layer, 1.36f, 1.36f);
    } else if (wide_defect == WIDE_PICTURE_CUT_TOP && picture) {
        move_layer(&layer, 100);
    } else if (wide_defect == WIDE_PICTURE_CUT_BOTTOM && picture) {
        move_layer(&layer, -100);
    } else if (wide_defect == WIDE_PICTURE_SHRUNK && picture) {
        resize_layer(&layer, 0.8f, 0.8f);
    } else if (wide_defect == WIDE_UV_CROP && picture) {
        ++((uint8_t *)(uintptr_t)word(layer.file + kSprites))[12];
    } else if (wide_defect == WIDE_FLAT_TWICE && memcmp(before, after, sizeof(before))) {
        resize_layer(&layer, 1 / view.across, 1 / view.down);
    } else if (wide_defect == WIDE_ZOOM_ALL && !memcmp(before, after, sizeof(before))) {
        resize_layer(&layer, needed, needed);
    } else if (wide_defect == WIDE_CHANGES_169) {
        resize_layer(&layer, 1.05f, 1.05f);
    }
}

static GuestHookStatus install_defective(uint8_t *image, uint64_t size, uint64_t entry, const GuestImageId *id, const GuestHook *hooks,
                                         size_t count, uint8_t *stubs, size_t stubs_size, size_t *bad) {
    static const struct {
        GuestHookHandler sound, defective;
    } kSwapped[] = {{wide_projection_hook, defective_projection}, {wide_fill_hook, defective_fill}, {wide_marker_hook, defective_marker},
                    {wide_passes_hook, defective_passes}, {wide_layer_hook, defective_layer},
                    {wide_copy_hook, defective_copy}};
    GuestHook changed[WIDE_SITE_FIRST_CONSTANT];
    memcpy(changed, hooks, count * sizeof(*hooks));
    for (size_t i = 0; i < count && wide_defect != WIDE_SOUND; ++i) {
        if (wide_defect == WIDE_WRONG_PLACE && hooks[i].handler == wide_layer_hook) {
            ++changed[i].offset;
            memcpy(changed[i].original, image + changed[i].offset, changed[i].length);
        }
        for (size_t swap = 0; swap < sizeof(kSwapped) / sizeof(*kSwapped); ++swap) {
            if (hooks[i].handler == kSwapped[swap].sound) changed[i].handler = kSwapped[swap].defective;
        }
    }
    return guest_hooks_install(image, size, entry, id, changed, count, stubs, stubs_size, bad);
}

int wide_view_install(uint8_t *image, uint64_t size, uint64_t entry, const char *build, int width, int height, uint8_t *stubs,
                      size_t stubs_size, char *why, size_t why_size) {
    static int old_width, old_height;
    first_kept = -1;
    title_seen = 0;
    if (!sound_install(image, size, entry, build, width, height, stubs, stubs_size, why, why_size)) return 0;
    if (wide_defect != WIDE_OLD_SHAPE) {
        old_width = 0;
    } else if (!old_width) {
        old_width = width;
        old_height = height;
    } else {
        wide_view_configure(wide_view_layout(build), old_width, old_height);
    }
    WideSiteFound sites[WIDE_SITE_COUNT];
    wide_view_locate(image, 0, build, sites, NULL, 0);
    for (size_t i = 0; wide_defect == WIDE_CAMERA_LIMIT_169 && i < installed.count; ++i) {
        if (installed.sites[i].offset == sites[WIDE_SITE_LIMIT_SHAPE].offset) {
            memcpy(image + installed.sites[i].offset, installed.sites[i].original, installed.sites[i].length);
        }
    }
    return 1;
}
