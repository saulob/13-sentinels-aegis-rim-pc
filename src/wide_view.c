#include "wide_view.h"

#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "code_shape.h"
#include "code_signature.h"
#include "host_memory.h"
#include "title_art.h"

/* ------------------------------------------------------------- what the hooks do --- */

static const float kWidth = 1920, kHeight = 1080;

static struct {
    WideLayout layout;
    float shape;            /* of the render target */
    float across, down;     /* the original picture's share of it */
    float width, height;    /* the target in the interface's units */
    float target[2];        /* and in pixels */
    float (GUEST_HOOK_ABI *tangent)(float);
} view;

static void (*cover_handler)(float kept);
static WideMapped game_mapped;
static void *(*card_take)(uint64_t size);
static uint64_t (*card_reads)(void);
static atomic_int art_frames;
static atomic_uint_fast64_t pass_list; /* the game's own, which stays where it is */
static _Atomic float filled[2]; /* by each of the two frames in turn, in times the original picture */
static atomic_int closed[2];    /* whether a black panel hides all of it */
static atomic_int titled[2];    /* whether the title's painting was drawn in it */

void wide_view_set_cover_handler(void (*handler)(float kept)) { cover_handler = handler; }

void wide_view_set_memory_map(WideMapped mapped) { game_mapped = mapped; }

void wide_view_set_card_memory(void *(*take)(uint64_t size), uint64_t (*reads)(void)) {
    card_take = take;
    card_reads = reads;
}

/* The game's mappings answer first: the system is only asked about what lies outside them. */
static int readable(const void *start, uint64_t size) {
    const uintptr_t at = (uintptr_t)start;
    const uint64_t lowest = 0x10000, past = 0x800000000000;
    if (at < lowest || at >= past || size > past - at) return 0;
    return (game_mapped && game_mapped(at, size)) || host_memory_readable(at, at + size);
}

/* A buffer descriptor holds 40 bits of an address, and the renderers look only into the game's mappings. */
static int drawable(const void *start, uint64_t size) {
    const uint64_t at = (uint64_t)(uintptr_t)start, past = UINT64_C(1) << 40;
    return at < past && size <= past - at && game_mapped && game_mapped((uintptr_t)at, size);
}

static WideCompositions compositions;
static _Atomic float told_expansion;
static atomic_uint camera_changes;

static struct {
    atomic_uint_fast64_t calls[WIDE_HOOKS], applied[WIDE_HOOKS], first[WIDE_HOOKS], layers[WIDE_LAYER_OUTCOMES], bad[WIDE_BAD_KINDS];
} counts;
static unsigned reported; /* the hooks the log has named, the render thread's own */

static uint64_t counted(const atomic_uint_fast64_t *count) { return atomic_load_explicit(count, memory_order_relaxed); }

static void count_one(atomic_uint_fast64_t *count) { atomic_fetch_add_explicit(count, 1, memory_order_relaxed); }

static int reject(WideBad kind) {
    count_one(&counts.bad[kind]);
    return 0;
}

static void count_call(WideHook hook) {
    if (!atomic_fetch_add_explicit(&counts.calls[hook], 1, memory_order_relaxed))
        atomic_store_explicit(&counts.first[hook], counted(&counts.calls[WIDE_HOOK_PASSES]), memory_order_relaxed);
}

static void count_applied(WideHook hook) { count_one(&counts.applied[hook]); }

WideHookCounts wide_view_hook_counts(void) {
    WideHookCounts now;
    for (int i = 0; i < WIDE_HOOKS; ++i) {
        now.calls[i] = counted(&counts.calls[i]);
        now.applied[i] = counted(&counts.applied[i]);
        now.first_frame[i] = counted(&counts.first[i]);
    }
    for (int i = 0; i < WIDE_LAYER_OUTCOMES; ++i) now.layers[i] = counted(&counts.layers[i]);
    for (int i = 0; i < WIDE_BAD_KINDS; ++i) now.bad[i] = counted(&counts.bad[i]);
    return now;
}

__attribute__((format(printf, 4, 5))) static void append(char *out, size_t size, size_t *used, const char *format, ...) {
    if (*used >= size) return;
    va_list values;
    va_start(values, format);
    const int length = vsnprintf(out + *used, size - *used, format, values);
    va_end(values);
    if (length > 0) *used += (size_t)length;
}

void wide_view_hook_text(char *out, size_t size) {
    static const char *const kNames[WIDE_HOOKS] = {"projection", "fill", "gradient", "render passes", "sprite layer",
                                                   "screen copy", "illustration", "marker", "camera limit"};
    static const char *const kOutcomes[WIDE_LAYER_OUTCOMES] = {"flat widened", "not a canvas", "incomplete",
                                                               "smaller than the canvas", "picture kept at its size",
                                                               "invalid data"};
    static const char *const kBad[WIDE_BAD_KINDS] = {"command", "resource", "sprite file", "element",
                                                     "numbers", "sprites",  "colours",     "passes"};
    const WideHookCounts now = wide_view_hook_counts();
    size_t used = 0;
    if (!size) return;
    out[0] = 0;
    append(out, size, &used, "calls/applied@first frame:");
    for (int i = 0; i < WIDE_HOOKS; ++i) {
        if (!now.calls[i]) append(out, size, &used, " %s not run;", kNames[i]);
        else append(out, size, &used, " %s %" PRIu64 "/%" PRIu64 "@%" PRIu64 ";", kNames[i], now.calls[i], now.applied[i], now.first_frame[i]);
    }
    append(out, size, &used, " layers");
    for (int i = 0; i < WIDE_LAYER_OUTCOMES; ++i) append(out, size, &used, " %s %" PRIu64 ",", kOutcomes[i], now.layers[i]);
    for (int i = 0; i < WIDE_BAD_KINDS; ++i)
        if (now.bad[i]) append(out, size, &used, " refused %s %" PRIu64 ",", kBad[i], now.bad[i]);
    append(out, size, &used, " frames with 16:9 kept %" PRIu64, now.calls[WIDE_HOOK_PASSES] - now.applied[WIDE_HOOK_PASSES]);
}

/* A line when a hook first runs, then at every doubling of the frames. */
static void report_hooks(void) {
    const uint64_t frame = counted(&counts.calls[WIDE_HOOK_PASSES]);
    unsigned seen = 0;
    for (int i = 0; i < WIDE_HOOKS; ++i) seen |= (unsigned)(counted(&counts.calls[i]) != 0) << i;
    if (seen == reported && (frame < 64 || frame & (frame - 1))) return;
    reported = seen;
    char text[WIDE_HOOK_TEXT];
    wide_view_hook_text(text, sizeof(text));
    printf("Wide hooks, frame %" PRIu64 ": %s\n", frame, text);
}

/* What the last textured layer over the canvas was. A thread that finds it in use leaves it as it is. */
static struct {
    atomic_flag busy;
    const uint8_t *element;
    WidePicture last;
} picture = {.busy = ATOMIC_FLAG_INIT};

static int take_picture(void) { return !atomic_flag_test_and_set_explicit(&picture.busy, memory_order_acquire); }

static void leave_picture(void) { atomic_flag_clear_explicit(&picture.busy, memory_order_release); }

static void forget_picture(void) {
    memset(&picture.last, 0, sizeof(picture.last));
    picture.element = NULL;
    leave_picture();
}

WidePicture wide_view_picture(void) {
    WidePicture seen = {0};
    if (!take_picture()) return seen;
    seen = picture.last;
    leave_picture();
    return seen;
}

void wide_view_picture_text(char *out, size_t size) {
    const WidePicture seen = wide_view_picture();
    size_t used = 0;
    if (!size) return;
    out[0] = 0;
    if (!seen.known) return;
    const float across = view.target[0] / view.width, up = view.target[1] / view.height;
    append(out, size, &used, "sprites %d of texture %d, its area %.3f-%.3f x %.3f-%.3f; shown %.0fx%.0f at %.0f, %.0f in %.0fx%.0f",
           seen.sprites, seen.texture, seen.area_low[0], seen.area_high[0], seen.area_low[1], seen.area_high[1],
           (seen.high[0] - seen.low[0]) * across, (seen.high[1] - seen.low[1]) * up, view.target[0] / 2 + seen.low[0] * across,
           view.target[1] / 2 - seen.high[1] * up, view.target[0], view.target[1]);
    append(out, size, &used, "; scaled by the port 1.000 x 1.000; past the 16:9 part as in the original: top %.0f, bottom %.0f, left %.0f, right %.0f"
           "; still or animated: unknown",
           fmaxf(0, (seen.high[1] - kHeight / 2) * up), fmaxf(0, (-kHeight / 2 - seen.low[1]) * up),
           fmaxf(0, (-kWidth / 2 - seen.low[0]) * across), fmaxf(0, (seen.high[0] - kWidth / 2) * across));
}

enum { kCanvases = 256 };
static atomic_uint_fast64_t canvases[kCanvases]; /* the render passes that show the interface, by address */

static void forget_canvases(void) {
    for (size_t i = 0; i < kCanvases; ++i) atomic_store(&canvases[i], 0);
}

static atomic_uint_fast64_t *canvas_slot(uint64_t pass) { return &canvases[pass / view.layout.pass_size % kCanvases]; }

static int is_canvas(uint64_t pass) { return pass && atomic_load_explicit(canvas_slot(pass), memory_order_relaxed) == pass; }

void wide_view_configure(const WideLayout *layout, int width, int height) {
    const float original = kWidth / kHeight;
    view.layout = *layout;
    view.shape = (float)width / (float)height;
    view.across = view.shape > original ? original / view.shape : 1;
    view.down = view.shape < original ? view.shape / original : 1;
    view.width = kWidth / view.across;
    view.height = kHeight / view.down;
    view.target[0] = (float)width;
    view.target[1] = (float)height;
    view.tangent = NULL;
    atomic_store(&art_frames, 0);
    atomic_store(&pass_list, 0);
    atomic_store(&filled[0], 0);
    atomic_store(&filled[1], 0);
    atomic_store(&closed[0], 0);
    atomic_store(&closed[1], 0);
    atomic_store(&titled[0], 0);
    atomic_store(&titled[1], 0);
    forget_picture();
    memset(&compositions, 0, sizeof(compositions));
    atomic_store(&told_expansion, 0);
    atomic_store(&camera_changes, 0);
    for (int i = 0; i < WIDE_HOOKS; ++i) {
        atomic_store(&counts.calls[i], 0);
        atomic_store(&counts.applied[i], 0);
        atomic_store(&counts.first[i], 0);
    }
    for (int i = 0; i < WIDE_LAYER_OUTCOMES; ++i) atomic_store(&counts.layers[i], 0);
    for (int i = 0; i < WIDE_BAD_KINDS; ++i) atomic_store(&counts.bad[i], 0);
    reported = 0;
    forget_canvases();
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

WideCamera wide_view_camera(void) {
    return (WideCamera){atomic_load(&told_expansion), atomic_load(&camera_changes)};
}

/* A line for each new shape of what the camera shows: its own zooms change both tangents alike. */
static void note_camera(const float matrix[16], const float viewport[4]) {
    if (matrix[15] != 0 || matrix[0] == 0 || matrix[5] == 0) return;
    const float expansion = fabsf(matrix[5] / matrix[0]) / (kWidth / kHeight);
    if (fabsf(expansion - atomic_load(&told_expansion)) < 0.005f) return;
    atomic_store(&told_expansion, expansion);
    const unsigned count = atomic_fetch_add(&camera_changes, 1) + 1;
    if (count > 4 && count & (count - 1)) return;
    printf("Wide camera: viewport %.0fx%.0f, seen at distance 1: across %.4f, up %.4f; %.3f times the width of 16:9 for that height"
           ", vertical field of view %.1f degrees, %.1f%% more at each side; change %u\n",
           viewport[2], viewport[3], 1 / fabsf(matrix[0]), 1 / fabsf(matrix[5]), expansion,
           2 * atanf(1 / fabsf(matrix[5])) * 57.29578f, fmaxf(0, expansion - 1) * 50, count);
}

/* The interface's projections span 1920 x 1080 around the centre. One with its origin in a corner copies a whole texture,
 * and a pass whose viewport has another shape renders a shadow or a picture of its own. */
void GUEST_HOOK_ABI wide_projection_hook(GuestRegs *regs) {
    float viewport[4], matrix[16];
    count_call(WIDE_HOOK_PROJECTION);
    if (!regs->rdi || !regs->rsi) return;
    atomic_store_explicit(canvas_slot(regs->rdi), 0, memory_order_relaxed);
    memcpy(viewport, (const uint8_t *)(uintptr_t)regs->rdi + view.layout.viewport, sizeof(viewport));
    memcpy(matrix, (const void *)(uintptr_t)regs->rsi, sizeof(matrix));
    if (!(viewport[2] > 0) || !(viewport[3] > 0) || !near_ratio(viewport[2] / viewport[3], view.shape, 0.01f)) return;
    if (matrix[0] == 0 || fabsf(matrix[12]) > 0.5f || fabsf(matrix[13]) > 0.5f) return;
    const float shape = fabsf(matrix[5] / matrix[0]);
    float across = 1, down = 1;
    if (near_ratio(shape, kWidth / kHeight, 0.002f)) {
        across = view.across;
        down = view.down;
        if (near_ratio(fabsf(matrix[0]), 2 / kWidth, 0.002f)) atomic_store_explicit(canvas_slot(regs->rdi), regs->rdi, memory_order_relaxed);
    } else if (view.down < 1 && matrix[15] == 0 && near_ratio(shape, view.shape, 0.002f)) {
        across = down = view.down; /* the game keeps the height of the view; this keeps its width */
    }
    if (across == 1 && down == 1) {
        note_camera(matrix, viewport);
        return;
    }
    for (int i = 0; i < 4; ++i) {
        matrix[4 * i] *= across;
        matrix[4 * i + 1] *= down;
    }
    note_camera(matrix, viewport);
    float *const copy = argument();
    memcpy(copy, matrix, sizeof(matrix));
    regs->rsi = (uint64_t)(uintptr_t)copy;
    count_applied(WIDE_HOOK_PROJECTION);
}

static const float kAll = 100;

static float reach(float at, float edge, float wanted) {
    if (at <= 0.5f - edge) return fminf(at, -wanted);
    if (at >= edge - 0.5f) return fmaxf(at, wanted);
    return at;
}

/* Fades, flashes and film bars: what spans the original width spans the new one. */
static int widen(uint64_t *const points[], int count) {
    float at[4][2], low = INFINITY, high = -INFINITY;
    for (int i = 0; i < count; ++i) {
        if (!*points[i]) return 0;
        memcpy(at[i], (const void *)(uintptr_t)*points[i], sizeof(at[i]));
        low = fminf(low, at[i][0]);
        high = fmaxf(high, at[i][0]);
    }
    if (low > 0.5f - kWidth / 2 || high < kWidth / 2 - 0.5f) return 0;
    for (int i = 0; i < count; ++i) {
        *points[i] = replaced_point(*points[i], reach(at[i][0], kWidth / 2, view.width / 2),
                                    reach(at[i][1], kHeight / 2, view.height / 2));
    }
    return 1;
}

static uint64_t word(const uint8_t *at) {
    uint64_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static uint32_t half_word(const uint8_t *at) {
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

/* NULL for one the list does not have, as the game's own lookup. */
static const uint8_t *pass_of(uint64_t list, uint32_t id) {
    const uint8_t *const range = (const uint8_t *)(uintptr_t)list;
    if (!readable(range + 8, 16)) return reject(WIDE_BAD_PASSES), NULL;
    const uint64_t first = word(range + 8), last = word(range + 16);
    if (last < first || id >= (last - first) / view.layout.pass_size) return NULL;
    const uint8_t *const pass = (const uint8_t *)(uintptr_t)first + (uint64_t)id * view.layout.pass_size;
    return readable(pass, view.layout.pass_size) ? pass : (reject(WIDE_BAD_PASSES), NULL);
}

static void note_filled(const uint8_t *pass, float times) {
    if (!readable(pass + view.layout.frame_index, 4)) return;
    _Atomic float *const frame = &filled[half_word(pass + view.layout.frame_index) & 1];
    float before = atomic_load(frame);
    while (before < times && !atomic_compare_exchange_weak(frame, &before, times)) {}
}

/* Black sides look the same covered or not, and stay covered. */
static int shows_colour(const uint8_t *colour) { return colour[3] >= 0x80 && (colour[0] | colour[1] | colour[2]) >= 0x10; }

void GUEST_HOOK_ABI wide_fill_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx};
    count_call(WIDE_HOOK_FILL);
    if (!widen(points, 2)) return;
    count_applied(WIDE_HOOK_FILL);
    if (!regs->rcx || !shows_colour((const uint8_t *)(uintptr_t)regs->rcx)) return;
    const uint64_t passes = atomic_load(&pass_list);
    const uint8_t *const pass = passes ? pass_of(passes, (uint32_t)regs->rdi) : NULL;
    if (pass) note_filled(pass, kAll);
}

void GUEST_HOOK_ABI wide_gradient_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx, &regs->rcx, &regs->r8};
    count_call(WIDE_HOOK_GRADIENT);
    if (widen(points, 4)) count_applied(WIDE_HOOK_GRADIENT);
}

void GUEST_HOOK_ABI wide_copy_hook(GuestRegs *regs) {
    uint64_t *const points[] = {&regs->rsi, &regs->rdx};
    int replaced = 0;
    count_call(WIDE_HOOK_COPY);
    for (int i = 0; i < 2; ++i) {
        float at[2];
        if (!*points[i]) continue;
        memcpy(at, (const void *)(uintptr_t)*points[i], sizeof(at));
        *points[i] = replaced_point(*points[i], at[0] / view.across, at[1] / view.down);
        replaced = 1;
    }
    if (replaced) count_applied(WIDE_HOOK_COPY);
}

/* Two frames: the picture is drawn into one frame while the one before it is recorded. */
void GUEST_HOOK_ABI wide_art_hook(GuestRegs *regs) {
    (void)regs;
    count_call(WIDE_HOOK_ART);
    count_applied(WIDE_HOOK_ART);
    atomic_store(&art_frames, 2);
}

/* A drawing command of one sprite layer: where it stands, and the element it shows. The elements around that are those of the
 * keyframes before and after. */
enum { kCommandMatrix = 0x10, kOpacityBefore = 5, kElement = 0x18 };
/* A sprite file in memory: a table for each kind of record. */
enum { kColours = 0xb0, kAreas = 0xb8, kPositions = 0xc0, kSprites = 0xd0 };
/* One sprite of it. Areas and positions are a middle, four corners and the first one again. */
enum { kSprite = 20, kKind = 5, kTexture = 7, kArea = 12, kColourIndex = 14, kPosition = 16, kColour = 24, kPoints = 48 };
enum { kPlain = 4, kMasked = 0x10 };

typedef struct {
    uint8_t *matrix;
    const uint8_t *file, *element;
    uint8_t opacity, colour[3];
    float low[2], high[2]; /* on the canvas */
} Layer;

typedef struct {
    int count, plain, masked;
    const uint8_t *first, *first_colours;
} LayerSprites;

static int all_finite(const float *values, int count) {
    for (int i = 0; i < count; ++i) {
        if (!isfinite(values[i])) return 0;
    }
    return 1;
}

/* Nothing is read through a pointer that does not hold what it should; `why` says which kind of failure it was. */
static int read_layer(uint8_t *command, Layer *layer, WideLayerOutcome *why) {
    enum { kTableBytes = 8 * 11, kElementBytes = 0x1c };
    *why = WIDE_LAYER_INVALID;
    if (!readable(command, view.layout.command_bounds + kElement + 8)) return reject(WIDE_BAD_COMMAND);
    const uint8_t *const fields = command + view.layout.command_bounds;
    const uint64_t resource = word(command + view.layout.command_resource), element = word(fields + kElement);
    if (!resource || !element) return *why = WIDE_LAYER_INCOMPLETE, 0;
    const uint8_t *const owner = (const uint8_t *)(uintptr_t)resource + view.layout.resource_file;
    if (!readable(owner, 8)) return reject(WIDE_BAD_RESOURCE);
    const uint64_t file = word(owner);
    float edges[4], matrix[16];
    if (!file) return *why = WIDE_LAYER_INCOMPLETE, 0;
    if (!readable((const uint8_t *)(uintptr_t)file + kColours, kTableBytes)) return reject(WIDE_BAD_FILE);
    if (!readable((const void *)(uintptr_t)element, kElementBytes)) return reject(WIDE_BAD_ELEMENT);
    *layer = (Layer){command + kCommandMatrix, (const uint8_t *)(uintptr_t)file, (const uint8_t *)(uintptr_t)element,
                     *(fields - kOpacityBefore), {0}, {INFINITY, INFINITY}, {-INFINITY, -INFINITY}};
    memcpy(layer->colour, fields - kOpacityBefore - sizeof(layer->colour), sizeof(layer->colour));
    memcpy(edges, layer->element, sizeof(edges));
    memcpy(matrix, layer->matrix, sizeof(matrix));
    if (!all_finite(edges, 4) || !all_finite(matrix, 16)) return reject(WIDE_BAD_NUMBERS);
    for (int corner = 0; corner < 4; ++corner) {
        const float x = edges[corner & 1 ? 2 : 0], y = edges[corner & 2 ? 3 : 1];
        for (int axis = 0; axis < 2; ++axis) {
            const float at = x * matrix[axis] + y * matrix[4 + axis] + matrix[12 + axis];
            layer->low[axis] = fminf(layer->low[axis], at);
            layer->high[axis] = fmaxf(layer->high[axis], at);
        }
    }
    return 1;
}

/* The bytes a table of the file has: up to the table that follows it. */
static uint64_t room(const uint8_t *file, uint64_t table) {
    enum { kTables = 11 };
    uint64_t next = UINT64_MAX, bytes;
    if (title_art_section((const void *)(uintptr_t)table, &bytes) >= 0) return bytes;
    for (int i = 0; i < kTables; ++i) {
        const uint64_t other = word(file + kColours + 8 * i);
        if (other > table && other < next) next = other;
    }
    return next - table;
}

static LayerSprites sprites_of(const Layer *layer) {
    enum { kFirst = 0x10, kCount = 0x16 };
    LayerSprites sprites = {0};
    const uint64_t table = word(layer->file + kSprites), colours = word(layer->file + kColours);
    uint16_t count, colour;
    memcpy(&count, layer->element + kCount, sizeof(count));
    if (!table || !colours || !count) return sprites;
    const uint64_t first = half_word(layer->element + kFirst);
    const uint8_t *sprite = (const uint8_t *)(uintptr_t)table + first * kSprite;
    sprites.count = -1; /* a range outside the file's tables */
    if ((first + count) * kSprite > room(layer->file, table) || !readable(sprite, (uint64_t)count * kSprite)) {
        reject(WIDE_BAD_SPRITES);
        return sprites;
    }
    memcpy(&colour, sprite + kColourIndex, sizeof(colour));
    if (((uint64_t)colour + 1) * kColour > room(layer->file, colours) ||
        !readable((const uint8_t *)(uintptr_t)colours + (size_t)colour * kColour, kColour)) {
        reject(WIDE_BAD_COLOURS);
        return sprites;
    }
    sprites.count = count;
    sprites.first = sprite;
    sprites.first_colours = (const uint8_t *)(uintptr_t)colours + (size_t)colour * kColour;
    for (unsigned i = 0; i < count; ++i, sprite += kSprite) {
        sprites.plain += (sprite[kKind] & kPlain) != 0;
        sprites.masked |= sprite[kKind] & kMasked;
    }
    return sprites;
}

/* How a flat layer is to grow: along `axis`, away from what stays where it is. */
typedef struct {
    int whole;  /* it covers the canvas */
    int beside; /* it comes in from one side, which only a light does that fades out inside the picture */
    float grow[2], fixed;
} Growth;

/* What covers the canvas, spans it from side to side, or comes in from one of its sides along all of it, reaches the new edge
 * there. 0 for everything else. */
static int growth(const Layer *layer, Growth *how) {
    enum { kRounding = 4 };
    const float original[2] = {kWidth / 2, kHeight / 2}, wanted[2] = {view.width / 2, view.height / 2};
    const int axis = wanted[1] > original[1], other = !axis;
    int low[2], high[2];
    for (int i = 0; i < 2; ++i) {
        low[i] = layer->low[i] <= kRounding - original[i];
        high[i] = layer->high[i] >= original[i] - kRounding;
    }
    const float from = layer->low[axis], to = layer->high[axis];
    *how = (Growth){low[0] && high[0] && low[1] && high[1], 0, {1, 1}, 0};
    if (low[axis] && high[axis]) {
        how->grow[axis] = fmaxf(1, wanted[axis] / fminf(-from, to));
        return 1;
    }
    if (low[axis] == high[axis] || !low[other] || !high[other] || to - from < 1) return 0;
    how->beside = 1;
    how->fixed = low[axis] ? to : from;
    how->grow[axis] = fmaxf(1, (low[axis] ? to + wanted[axis] : wanted[axis] - from) / (to - from));
    return 1;
}

static void scale_layer(const Layer *layer, const Growth *how) {
    const int axis = how->grow[1] > 1;
    float matrix[16];
    memcpy(matrix, layer->matrix, sizeof(matrix));
    for (int row = 0; row < 4; ++row) matrix[4 * row + axis] *= how->grow[axis];
    matrix[12 + axis] += (1 - how->grow[axis]) * how->fixed;
    memcpy(layer->matrix, matrix, sizeof(matrix));
}

static void note_layer(const uint8_t *pass, const Layer *layer, float across, float down) {
    note_filled(pass, view.across < 1 ? fminf(-layer->low[0], layer->high[0]) * across / (kWidth / 2)
                                      : fminf(-layer->low[1], layer->high[1]) * down / (kHeight / 2));
}

/* A translucent film shows nothing beside a picture: its own colour and the keyframe's opacity both count. */
static int fills(const uint8_t *colour, uint8_t opacity) { return shows_colour(colour) && colour[3] * opacity / 255 >= 0x80; }

/* What a sprite names in another table, NULL when the file does not have it. */
static const uint8_t *record_of(const uint8_t *file, int table, uint64_t index, uint64_t size) {
    const uint64_t start = word(file + table);
    const uint8_t *const record = (const uint8_t *)(uintptr_t)start + index * size;
    return start && (index + 1) * size <= room(file, start) && readable(record, size) ? record : NULL;
}

static void note_picture(const Layer *layer, const LayerSprites *sprites) {
    if (!take_picture()) return;
    WidePicture *const last = &picture.last;
    memcpy(last->low, layer->low, sizeof(last->low));
    memcpy(last->high, layer->high, sizeof(last->high));
    if (picture.element != layer->element || last->sprites != sprites->count) {
        picture.element = layer->element;
        last->sprites = sprites->count;
        last->texture = -1;
        for (int axis = 0; axis < 2; ++axis) last->area_low[axis] = INFINITY, last->area_high[axis] = -INFINITY;
        for (int i = 0; i < sprites->count; ++i) {
            const uint8_t *const sprite = sprites->first + (size_t)i * kSprite;
            uint16_t area;
            memcpy(&area, sprite + kArea, sizeof(area));
            const uint8_t *const points = sprite[kKind] & kPlain ? NULL : record_of(layer->file, kAreas, area, kPoints);
            if (!points) continue;
            last->texture = sprite[kTexture];
            for (int corner = 1; corner < 5; ++corner) {
                float at[2];
                memcpy(at, points + 8 * corner, sizeof(at));
                for (int axis = 0; axis < 2; ++axis) {
                    last->area_low[axis] = fminf(last->area_low[axis], at[axis]);
                    last->area_high[axis] = fmaxf(last->area_high[axis], at[axis]);
                }
            }
        }
        last->known = last->texture >= 0 && all_finite(last->area_low, 2) && all_finite(last->area_high, 2);
    }
    leave_picture();
}

/* Whether a flat black sprite of a layer hides the whole canvas, as the panel of a scene change does once it is there. */
static int hides_canvas(const Layer *layer, const LayerSprites *sprites) {
    if ((layer->colour[0] | layer->colour[1] | layer->colour[2]) >= 0x10 || layer->opacity < 0xf8) return 0;
    float matrix[16];
    memcpy(matrix, layer->matrix, sizeof(matrix));
    if (fabsf(matrix[1]) > 0.001f || fabsf(matrix[4]) > 0.001f) return 0;
    for (int i = 0; i < sprites->count; ++i) {
        const uint8_t *const sprite = sprites->first + (size_t)i * kSprite;
        if (!(sprite[kKind] & kPlain) || sprite[kKind] & kMasked) continue;
        uint16_t own;
        memcpy(&own, sprite + kColourIndex, sizeof(own));
        const uint8_t *const points = record_of(layer->file, kPositions, half_word(sprite + kPosition), kPoints);
        const uint8_t *const colour = record_of(layer->file, kColours, own, kColour);
        if (!points || !colour || colour[3] < 0xf8) continue;
        float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
        for (int corner = 1; corner < 5; ++corner) {
            float at[2];
            memcpy(at, points + 8 * corner, sizeof(at));
            for (int axis = 0; axis < 2; ++axis) {
                const float there = at[axis] * matrix[5 * axis] + matrix[12 + axis];
                low[axis] = fminf(low[axis], there);
                high[axis] = fmaxf(high[axis], there);
            }
        }
        if (low[0] <= -kWidth / 2 && high[0] >= kWidth / 2 && low[1] <= -kHeight / 2 && high[1] >= kHeight / 2) return 1;
    }
    return 0;
}

static int fades_out(const LayerSprites *sprites) {
    for (int corner = 1; sprites->count == 1 && corner < 5; ++corner) {
        if (sprites->first_colours[4 * corner + 3] < 0x10) return 1;
    }
    return 0;
}

/* The title's painting, once it has its sides, marks the frame as one that shows them. */
static void note_title(const uint8_t *pass, const Layer *layer) {
    static atomic_flag said_shown = ATOMIC_FLAG_INIT, said_refused = ATOMIC_FLAG_INIT, said_confirmed = ATOMIC_FLAG_INIT;
    if (view.across >= 1 || !readable(pass + view.layout.frame_index, 4)) return;
    const TitleArtMemory memory = {readable, drawable, card_take, card_reads};
    const TitleArtResult result = title_art_show((uint8_t *)(uintptr_t)layer->file, layer->element, (int)lroundf(view.width), &memory);
    if (result == TITLE_ART_OTHER) return;
    const TitleArtReport report = title_art_report();
    if (result == TITLE_ART_REFUSED) {
        if (!atomic_flag_test_and_set(&said_refused))
            printf("Title art: the game's own title at 16:9, %s\n", report.refusal);
        return;
    }
    atomic_store(&titled[half_word(pass + view.layout.frame_index) & 1], 1);
    if (!atomic_flag_test_and_set(&said_shown))
        printf("Title art: a layout prepared for a %d-wide picture, %d units on each side of its %d: %u sprites instead of %u, %d "
               "of the painting and %d of the rubble added in %d elements, %d petal keyframes faded beside it, %zu KiB of memory "
               "the graphics card reads. What is added is made from the title's own art and is not original artwork\n",
               (int)lroundf(view.width), (int)lroundf((view.width - kWidth) / 2), (int)kWidth, report.extended, report.sprites,
               report.painting, report.foreground, report.elements, report.particles, title_art_cost().bytes / 1024);
    if (report.confirmed && card_reads && !atomic_flag_test_and_set(&said_confirmed))
        printf("Title art: the renderer has read the prepared layout for its draws; that the picture is right is not checked\n");
}

/* A flat piece over the whole canvas or along one of its sides, such as a fade, the dark frame of a scene or a light from the
 * side, reaches the new edges. A picture keeps its size and place: enlarging it would cut off what the game shows of it. */
static WideLayerOutcome widen_layer(const GuestRegs *regs) {
    Layer layer;
    Growth how;
    if (!regs->r12) return WIDE_LAYER_INCOMPLETE;
    if (!is_canvas(regs->rcx)) return WIDE_LAYER_NOT_CANVAS;
    WideLayerOutcome why;
    if (!read_layer((uint8_t *)(uintptr_t)regs->r12, &layer, &why)) return why;
    if (!growth(&layer, &how)) return WIDE_LAYER_SMALL;
    const LayerSprites sprites = sprites_of(&layer);
    if (sprites.count <= 0) return sprites.count ? WIDE_LAYER_INVALID : WIDE_LAYER_INCOMPLETE;
    const uint8_t *const pass = (const uint8_t *)(uintptr_t)regs->rcx;
    if (sprites.plain != sprites.count || sprites.masked) {
        if (!how.whole) return WIDE_LAYER_SMALL;
        note_picture(&layer, &sprites);
        note_title(pass, &layer);
        if (sprites.plain && hides_canvas(&layer, &sprites) && readable(pass + view.layout.frame_index, 4))
            atomic_store(&closed[half_word(pass + view.layout.frame_index) & 1], 1);
        return WIDE_LAYER_PICTURE_KEPT;
    }
    /* Short of the whole canvas, what enters from a side or would grow taller has to be a light: a menu's panel does not. */
    if ((how.beside || (!how.whole && how.grow[1] > 1)) && !fades_out(&sprites)) return WIDE_LAYER_SMALL;
    scale_layer(&layer, &how);
    if (how.whole && sprites.count == 1 && fills(sprites.first_colours, layer.opacity))
        note_layer(pass, &layer, how.grow[0], how.grow[1]);
    return WIDE_LAYER_GROWN;
}

void GUEST_HOOK_ABI wide_layer_hook(GuestRegs *regs) {
    count_call(WIDE_HOOK_LAYER);
    const WideLayerOutcome outcome = widen_layer(regs);
    count_one(&counts.layers[outcome]);
    if (outcome == WIDE_LAYER_GROWN) count_applied(WIDE_HOOK_LAYER);
}

static int has_commands(const uint8_t *pass) {
    enum { kQueue = 0x20, kMostQueues = 4096 };
    const uint32_t index = half_word(pass + view.layout.frame_index);
    const uint8_t *const queues = pass + view.layout.frame + (~index & 1) * view.layout.frame_size + view.layout.queue;
    if (!readable(queues, 16)) return 0;
    const uint64_t begin = word(queues), end = word(queues + 8);
    if (!begin || end < begin || end - begin > kMostQueues * kQueue || !readable((const void *)(uintptr_t)begin, end - begin)) return 0;
    for (uint64_t at = begin; at + kQueue <= end; at += kQueue) {
        const uint8_t *const queue = (const uint8_t *)(uintptr_t)at;
        if (word(queue + 8) != word(queue + 16)) return 1;
    }
    return 0;
}

/* The passes that show the world, from the first one of the build. */
static const uint32_t kWorldPasses = 0x6ffff;

/* The shape of what stays uncovered around the centre, 0 when all of the target does. */
static float kept_shape(float times) {
    const float original = kWidth / kHeight, close = 0.998f, most = fmaxf(times, 1);
    if (view.across < 1) return most * view.across >= close ? 0 : original * most;
    if (view.down < 1) return most * view.down >= close ? 0 : original / most;
    return 0;
}

const char *wide_composition_name(WideComposition composition) {
    static const char *const kNames[WIDE_COMPOSITIONS] = {
        "world, more of it beside the 16:9 part", "flat colour over the whole target, pictures at their own size",
        "16:9 illustration with its own text", "16:9 picture preserved, nothing real beside it",
        "scene change behind black, the sides with it",
        "title screen, its art continued beside the 16:9 part"};
    return (unsigned)composition < WIDE_COMPOSITIONS ? kNames[composition] : "";
}

/* A line for each kind at first, then only at every doubling of the changes. */
static void note_composition(WideComposition now, float kept) {
    WideCompositions *const all = &compositions;
    const int first = !all->frames[now]++;
    if (all->frames[now] > 1 && all->now == now) return;
    all->now = now;
    ++all->changes;
    if (!first && all->changes & (all->changes - 1)) return;
    printf("Wide picture: %s, nothing cut or stretched", wide_composition_name(now));
    if (kept > 0) printf(", shape kept %.3f of %.3f", kept, view.shape);
    printf("; change %u, frames %u/%u/%u/%u/%u/%u\n", all->changes, all->frames[0], all->frames[1], all->frames[2], all->frames[3],
           all->frames[4], all->frames[5]);
    char shown[WIDE_PICTURE_TEXT];
    if (now != WIDE_WORLD && now != WIDE_CLOSED) wide_view_picture_text(shown, sizeof(shown));
    else shown[0] = 0;
    if (shown[0]) printf("Wide picture: %s\n", shown);
}

WideCompositions wide_view_compositions(void) { return compositions; }

/* The render thread's object is in r12; it has just seen that a frame's passes are there. */
void GUEST_HOOK_ABI wide_passes_hook(GuestRegs *regs) {
    enum { kPassesToRecord = 0x540 };
    count_call(WIDE_HOOK_PASSES);
    report_hooks();
    if (!cover_handler) return;
    const uint8_t *const held = (const uint8_t *)(uintptr_t)regs->r12 + kPassesToRecord;
    if (!readable(held, 8)) return;
    const uint64_t list = word(held);
    if (!list) return;
    const uint8_t *const first = pass_of(list, 0);
    int world = 0;
    for (uint32_t left = kWorldPasses; left && !world; left &= left - 1) {
        const uint8_t *const pass = pass_of(list, view.layout.first_world_pass + (uint32_t)__builtin_ctz(left));
        world = pass && has_commands(pass);
    }
    const int art = atomic_load(&art_frames);
    if (art > 0) atomic_store(&art_frames, art - 1);
    atomic_store(&pass_list, list);
    const uint32_t recorded = first ? ~half_word(first + view.layout.frame_index) & 1 : 0;
    const float times = first ? atomic_exchange(&filled[recorded], 0) : 0;
    const int black = first && atomic_exchange(&closed[recorded], 0);
    const int title = first && atomic_exchange(&titled[recorded], 0);
    const float kept = art || black ? kept_shape(1) : world || title ? 0 : kept_shape(times);
    note_composition(art     ? WIDE_ILLUSTRATION
                     : black ? WIDE_CLOSED
                     : title ? WIDE_TITLE
                     : world ? WIDE_WORLD
                     : !kept ? WIDE_FLAT
                             : WIDE_ORIGINAL,
                     kept);
    if (!kept) count_applied(WIDE_HOOK_PASSES);
    cover_handler(kept);
}

static float low_float(const uint8_t *xmm) {
    float value;
    memcpy(&value, xmm, sizeof(value));
    return value;
}

static void set_low_float(uint8_t *xmm, float value) { memcpy(xmm, &value, sizeof(value)); }

void GUEST_HOOK_ABI wide_marker_hook(GuestRegs *regs) {
    count_call(WIDE_HOOK_MARKER);
    count_applied(WIDE_HOOK_MARKER);
    set_low_float(regs->xmm[2], low_float(regs->xmm[2]) + (view.width - kWidth) / 2);
    set_low_float(regs->xmm[3], low_float(regs->xmm[3]) + (view.height - kHeight) / 2);
}

void GUEST_HOOK_ABI wide_limit_hook(GuestRegs *regs) {
    count_call(WIDE_HOOK_LIMIT);
    if (view.down == 1 || !view.tangent) return;
    count_applied(WIDE_HOOK_LIMIT);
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
    {0xb90, 0x280, 0x3c0, 0x3e0, 0xb80, 0x3c0, 0xb, 0x190, 0x78, 0x180},
    {"[554889e55350]c5fa10064889fbc5fa118780000000",
     "[554889e54157]415641554154534883ec184189fcbf60000000",
     "[554889e54157]415641554154534883ec184c8b6d10897dd4bf60000000",
     "410f95842448050000e8????????[498b56104d8b4608]48b8",
     "0fb681800b0000[8b96b8000000]4c89e64869c0e0030000",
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
     "410f95842448050000e8????????[4d8b571048b8bdcae28c760f5bdf]", \
     "[4c89e64189442458]0fb68140090000418b97b80000004869c020030000", \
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

static const CodeForm kEarlier = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x300, 0xb, 0x188, 0x70, 0x160}, EARLIER_CODE(LIMIT_SHAPE_USA)};
static const CodeForm kAsia = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x300, 0xb, 0x188, 0x70, 0x160}, EARLIER_CODE(LIMIT_SHAPE_FIRST)};
static const CodeForm kJapan100 = {{0x950, 0x1c0, 0x300, 0x320, 0x940, 0x300, 0xa, 0x188, 0x70, 0x160}, EARLIER_CODE(LIMIT_SHAPE_FIRST)};

typedef struct {
    const char *build;
    const CodeForm *form;
    uint32_t textured, marker; /* what the copies, the illustrations and the marker's place call */
    uint32_t offsets[WIDE_SITE_COUNT];
} BuildSites;

static const BuildSites kBuilds[] = {
    {"CUSA19610-1.00", &kEarlier, 0x65ad00, 0x17b00,
     {0x67bf50, 0x65ab40, 0x6595b0, 0x685554, 0x637556, 0xd350, 0xebe6, 0xef00, 0x1194b, 0x2a33b, 0x391d3c, 0x391e35, 0x391f14,
      0x2dbcf5, 0x3dbe56, 0x3dbe78, 0x10eff, 0x10f79, 0x10f86, 0x10fce, 0x10ff8, 0x11046, 0x11e1a, 0x3796b0, 0x3796b8,
      0x3796ca, 0x3796d2, 0x379f7a, 0x379f82, 0x379f94, 0x379f9c}},
    {"CUSA19610-1.01", &kEarlier, 0x65cf40, 0x17b00,
     {0x67e190, 0x65cd80, 0x65b7f0, 0x6877e4, 0x638bce, 0xd350, 0xebe6, 0xef00, 0x1194b, 0x2a3eb, 0x39310c, 0x393205, 0x3932e4,
      0x2dc695, 0x3dd3b6, 0x3dd3d8, 0x10eff, 0x10f79, 0x10f86, 0x10fce, 0x10ff8, 0x11046, 0x11e1a, 0x37a040, 0x37a048,
      0x37a05a, 0x37a062, 0x37a90a, 0x37a912, 0x37a924, 0x37a92c}},
    {"CUSA19610-1.02", &kLater, 0x5927a0, 0x19c20,
     {0x5b79f0, 0x592600, 0x590fd0, 0x5c0fe7, 0x56d798, 0xe9fe, 0x10836, 0x10c6b, 0x1361f, 0x2c882, 0x34d066, 0x34d12d, 0, 0x299a2a,
      0x395e76, 0x395ea6, 0x12bbf, 0x12c39, 0x12c46, 0x12c8e, 0x12cb1, 0x12cfd, 0x13a2e, 0x334855, 0x33485d, 0x33486f,
      0x334877, 0x334fea, 0x334ff2, 0x335004, 0x33500c}},
    {"CUSA10602-1.00", &kJapan100, 0x5ee7d0, 0x17930,
     {0x60eb00, 0x5ee610, 0x5ed070, 0x619134, 0x5cb0ff, 0xd13b, 0xe9f6, 0xed10, 0x11760, 0x2a1fb, 0x32c88c, 0x32c985, 0x32ca64,
      0x27430a, 0x3731e6, 0x373203, 0x10d0f, 0x10d89, 0x10d96, 0x10dde, 0x10e08, 0x10e56, 0x11c3a, 0x314a40, 0x314a48,
      0x314a5a, 0x314a62, 0x3152ea, 0x3152f2, 0x315304, 0x31530c}},
    {"CUSA10602-1.03", &kEarlier, 0x65b310, 0x17ac0,
     {0x67c630, 0x65b150, 0x659bc0, 0x685c84, 0x636e0e, 0xd350, 0xebe6, 0xef00, 0x1190b, 0x2a08b, 0x39210c, 0x392205, 0x3922e4,
      0x2dbe55, 0x3db5d6, 0x3db5f8, 0x10ebf, 0x10f39, 0x10f46, 0x10f8e, 0x10fb8, 0x11006, 0x11dda, 0x3794c0, 0x3794c8,
      0x3794da, 0x3794e2, 0x379d8a, 0x379d92, 0x379da4, 0x379dac}},
    {"CUSA10602-1.04", &kLater, 0x590a30, 0x19c20,
     {0x5b5c80, 0x590890, 0x58f260, 0x5bf277, 0x56ba28, 0xe9fe, 0x10836, 0x10c6b, 0x1361f, 0x2c552, 0x34c0e6, 0x34c1ad, 0, 0x29956a,
      0x394106, 0x394136, 0x12bbf, 0x12c39, 0x12c46, 0x12c8e, 0x12cb1, 0x12cfd, 0x13a2e, 0x333f65, 0x333f6d, 0x333f7f,
      0x333f87, 0x3346fa, 0x334702, 0x334714, 0x33471c}},
    {"CUSA18093-1.00", &kAsia, 0x660b90, 0x17d20,
     {0x6813f0, 0x6609d0, 0x65f430, 0x68b9b4, 0x63d4cf, 0xd52b, 0xede6, 0xf100, 0x11b50, 0x2a66b, 0x39de0c, 0x39df05, 0x39dfe4,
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
    {"sprite layer", wide_layer_hook},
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

/* The game's two functions that put a point of one render pass into another. Nothing is changed in them; the interface over the
 * scene relies on them. */
static const char kConversion[] = "554889e5415741565350c5f8100189d34189f74989fec5f81107e8????????488b784089dee8????????4889c3e8????????"
                                  "488b78404489fee8????????";
static const char kLaterConversion[] = "554889e541574156415453c5f810014189d64189f74989fcc5f81107e8????????488b78404489f6e8????????4889c3"
                                       "e8????????488b78404489fee8????????";
enum { kConversionCount = 2 };
static const uint32_t kConversions[kBuildCount][kConversionCount] = {
    {0x85710, 0x625e20}, {0x860b0, 0x627410}, {0x855f0, 0x55c3c0}, {0x82dd0, 0x5baa00},
    {0x854a0, 0x625650}, {0x85030, 0x55a650}, {0x87c80, 0x62cdd0},
};

typedef struct {
    uint32_t found, first;
} Times;

static const CodeForm *const kForms[] = {&kLater, &kEarlier, &kAsia, &kJapan100};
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
    if (!known) return 0;
    return point < WIDE_SITE_COUNT ? known->offsets[point] : point < WIDE_SITE_COUNT + kConversionCount ? kConversions[known - kBuilds][point - WIDE_SITE_COUNT] : 0;
}

static size_t find_all(const uint8_t *image, uint64_t size, const Pattern *pattern, uint32_t *places, size_t most) {
    size_t count = 0;
    for (uint64_t at = 0; at + pattern->length <= size; ++at) {
        if (image[at] != (uint8_t)pattern->code[0] || !code_signature_matches(image + at, pattern->code, pattern->length)) continue;
        if (count < most) places[count] = (uint32_t)at;
        ++count;
    }
    return count;
}

static void survey_conversion(const uint8_t *image, uint64_t size, const char *name, size_t found, uint32_t offset, const Pattern *pattern,
                              CodeSurvey *survey) {
    CodePoint *const point = code_survey_point(survey, name, 1, (uint32_t)found, offset, (uint32_t)pattern->length);
    point->unchecked = 1;
    code_survey_near(point, image, size, pattern->code, pattern->length, 0);
}

static void survey_conversions(const uint8_t *image, uint64_t size, const CodeForm *form, CodeSurvey *survey) {
    static const char *const kNames[kConversionCount] = {"conversion of the engine", "conversion of the interface"};
    Pattern usual, later;
    uint32_t places[kConversionCount] = {0}, other = 0;
    read_pattern(kConversion, &usual);
    read_pattern(kLaterConversion, &later);
    const size_t count = find_all(image, size, &usual, places, kConversionCount);
    if (form == &kLater) {
        survey_conversion(image, size, kNames[0], count, places[0], &usual, survey);
        survey_conversion(image, size, kNames[1], find_all(image, size, &later, &other, 1), other, &later, survey);
        return;
    }
    for (unsigned i = 0; i < kConversionCount; ++i)
        survey_conversion(image, size, kNames[i], count > kConversionCount ? count : i < count, places[i], &usual, survey);
}

enum { kPicture = WIDE_SITE_COUNT, kPlaceCount }; /* the function that draws a picture, learned from any place that calls it */

typedef struct {
    const uint8_t *image;
    uint64_t size;
    const CodeReferences *references;
    uint32_t picture;
} Searched;

static int draws_picture(size_t site) { return site >= WIDE_SITE_COPY_0 && site < WIDE_SITE_MARKER; }

static uint32_t known_place(const void *context, size_t build, size_t place) {
    const CodeReferences *const references = ((const Searched *)context)->references;
    if (build >= kBuildCount || !code_reference(references, kBuilds[build].build)) return 0;
    return place == kPicture ? kBuilds[build].textured : kBuilds[build].offsets[place];
}

static void learn_places(void *context, CodeShapePlace *places) {
    Searched *searched = context;
    for (unsigned site = WIDE_SITE_COPY_0; !searched->picture && site < WIDE_SITE_MARKER; ++site) {
        if (places[site].how == CODE_FOUND_NOT || places[site].how == CODE_FOUND_CLOSED) continue;
        searched->picture = code_call_target(searched->image, searched->size, places[site].at);
    }
    if (searched->picture) places[kPicture] = (CodeShapePlace){CODE_FOUND_RELATION, searched->picture, 0, 0, 0, 0, 0};
}

static int place_fits(const void *context, size_t site, uint32_t at) {
    const Searched *searched = context;
    if (site < WIDE_SITE_COPY_0) return 1;
    const uint32_t end = at + code_shape_length(searched->image, searched->size, at);
    if (site >= WIDE_SITE_FIRST_CONSTANT) return end >= at + 4 && !meaning_problem(searched->image, searched->size, (unsigned)site, end, 0, 0);
    const uint32_t called = code_call_target(searched->image, searched->size, at);
    return called && (!draws_picture(site) || !searched->picture || called == searched->picture);
}

/* Which calls of the picture function the screen copies and illustrations are, counted from 1 through the image; 0 for none. */
static const uint8_t kPictureCalls[kBuildCount][WIDE_SITE_MARKER - WIDE_SITE_COPY_0] = {
    {2, 3, 4, 6, 8, 26, 27, 28}, {2, 3, 4, 6, 8, 26, 27, 28}, {2, 3, 4, 6, 8, 25, 26, 0},  {2, 3, 4, 6, 8, 27, 28, 29},
    {2, 3, 4, 6, 8, 26, 27, 28}, {2, 3, 4, 6, 8, 25, 26, 0},  {2, 3, 4, 6, 8, 27, 28, 29},
};

/* 0 when the builds compared with do not agree. */
static unsigned known_number(const Searched *searched, size_t site) {
    unsigned number = 0;
    for (size_t i = 0; i < kBuildCount; ++i) {
        const unsigned there = kPictureCalls[i][site - WIDE_SITE_COPY_0];
        if (!code_reference(searched->references, kBuilds[i].build)) continue;
        if (!there || (number && number != there)) return 0;
        number = there;
    }
    return number;
}

/* Only before a later call that has its known number: a call more or less in between would have changed that one. */
static unsigned call_number(const void *context, const CodeShapePlace *places, size_t site, unsigned *beside) {
    const Searched *searched = context;
    const unsigned number = draws_picture(site) ? known_number(searched, site) : 0;
    for (unsigned other = (unsigned)site + 1; number && other < WIDE_SITE_MARKER; ++other) {
        const CodeFound how = places[other].how;
        const unsigned expected = known_number(searched, other);
        if (how == CODE_FOUND_NOT || how == CODE_FOUND_CLOSED || !expected) continue;
        unsigned calls = 0;
        for (uint64_t at = 0; (at = code_next_call(searched->image, searched->size, searched->picture, at)) <= places[other].at; ++at) ++calls;
        *beside = other;
        return calls == expected ? number : 0;
    }
    return 0;
}

/* Whether what reads the site's constant can be none of the other sites. */
static int told_by_constant(const void *context, size_t site) {
    (void)context;
    if (site < WIDE_SITE_FIRST_CONSTANT) return 0;
    const size_t wanted = site - WIDE_SITE_FIRST_CONSTANT;
    const int count = kConstants[wanted].count;
    for (size_t other = 0; other < kConstantCount; ++other) {
        if (other != wanted && kConstants[other].count >= count && !memcmp(kConstants[other].value, kConstants[wanted].value, (size_t)count * sizeof(float)))
            return 0;
    }
    return 1;
}

static uint32_t called_function(const void *context, size_t site) { return draws_picture(site) ? ((const Searched *)context)->picture : 0; }

/* The place right behind the code that leads to it in a known form, when the image has that code once. A short lead is common to
 * unrelated code. */
static uint32_t behind_lead(const uint8_t *image, uint64_t size, const Pattern *known) {
    enum { SHORTEST_LEAD = 10 };
    Pattern lead = *known;
    size_t fixed = 0;
    uint32_t place = 0;
    lead.length = known->site;
    for (size_t i = 0; i < lead.length; ++i) fixed += lead.code[i] != CODE_ANY;
    if (fixed < SHORTEST_LEAD || lead.code[0] == CODE_ANY || find_all(image, size, &lead, &place, 1) != 1) return 0;
    return place + (uint32_t)lead.length;
}

/* The places the bytes of no known form lead to, by their structure. */
static void find_shapes(const uint8_t *image, uint64_t size, const CodeReferences *references, const Pattern best[WIDE_SITE_COUNT],
                        CodeShapePlace places[kPlaceCount]) {
    CodeShape shapes[kFormCount][WIDE_SITE_COUNT] = {{{0}}};
    Pattern(*const patterns)[WIDE_SITE_COUNT] = malloc(kFormCount * sizeof(*patterns));
    Searched searched = {image, size, references, 0};
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        const uint32_t found = best[site].found;
        places[site].how = !found ? CODE_FOUND_NOT : found == 1 ? CODE_FOUND_EXACT : CODE_FOUND_CLOSED;
        places[site].at = found ? best[site].first : 0;
    }
    for (size_t i = 0; patterns && i < kFormCount; ++i) {
        if (!build_of(references, kForms[i])) continue;
        for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
            read_pattern(kForms[i]->code[site], &patterns[i][site]);
            if (patterns[i][site].length) shapes[i][site] = (CodeShape){patterns[i][site].code, patterns[i][site].length, patterns[i][site].site};
        }
    }
    const CodeShapeSearch search = {kFormCount, WIDE_SITE_COUNT, kPlaceCount, &shapes[0][0], kBuildCount, known_place, &searched, learn_places, place_fits, called_function, call_number, told_by_constant};
    if (patterns) code_shape_find(image, size, &search, places);
    for (unsigned site = 0; patterns && site < WIDE_SITE_COUNT; ++site) {
        uint32_t at = 0;
        int agree = 1;
        for (size_t i = 0; places[site].how == CODE_FOUND_NOT && i < kFormCount; ++i) {
            const uint32_t behind = shapes[i][site].code ? behind_lead(image, size, &patterns[i][site]) : 0;
            agree = agree && (!at || !behind || at == behind);
            if (behind) at = behind;
        }
        if (at && agree && place_fits(&searched, site, at)) places[site] = (CodeShapePlace){CODE_FOUND_STRUCTURE, at, 0, 0, 0, 0, 0};
    }
    free(patterns);
}

/* The world is drawn from this pass on. The engine converts to the last pass of the world, and every known build has the first
 * one the same number of passes before it; the code that says so is not looked at by any check of the feature. */
static uint32_t world_pass_from_code(const uint8_t *image, uint64_t size, uint32_t conversion) {
    enum { LAST_PASS_AFTER_FIRST = 6, ARGUMENTS = 0x30, MOST_PASSES = 128 };
    uint32_t times[MOST_PASSES] = {0}, most = 0, last = 0;
    for (uint64_t at = 0; (at = code_next_call(image, size, conversion, at)) != UINT64_MAX; ++at) {
        for (uint64_t before = at > ARGUMENTS ? at - ARGUMENTS : 0; before + 5 <= at; ++before) {
            uint32_t pass;
            if (image[before] != 0xba) continue; /* mov edx, pass */
            memcpy(&pass, image + before + 1, 4);
            if (pass < MOST_PASSES) ++times[pass];
        }
    }
    unsigned several = 0;
    for (uint32_t pass = 0; pass < MOST_PASSES; ++pass) {
        several = times[pass] == most ? several + 1 : times[pass] > most ? 1 : several;
        if (times[pass] > most) most = times[last = pass];
    }
    return most > 1 && several == 1 && last > LAST_PASS_AFTER_FIRST ? last - LAST_PASS_AFTER_FIRST : 0;
}

/* Two forms can be the same code with another first pass: a build whose every place matches says which one this is. */
static const CodeForm *own_form(const CodeReferences *references, const Pattern best[WIDE_SITE_COUNT], unsigned tied) {
    for (size_t i = 0; i < kBuildCount; ++i) {
        unsigned form = 0, site = 0;
        while (form < kFormCount && kForms[form] != kBuilds[i].form) ++form;
        if (!(tied >> form & 1) || !code_reference(references, kBuilds[i].build)) continue;
        while (site < WIDE_SITE_COUNT && (!best[site].length || (best[site].found == 1 && best[site].first == kBuilds[i].offsets[site]))) ++site;
        if (site == WIDE_SITE_COUNT) return kBuilds[i].form;
    }
    return NULL;
}

/* Zero when forms that fit equally well do not agree. */
static uint32_t shared_first_pass(const CodeForm *form, unsigned tied) {
    for (size_t i = 0; i < kFormCount; ++i) {
        if (tied >> i & 1 && kForms[i]->layout.first_world_pass != form->layout.first_world_pass) return 0;
    }
    return form->layout.first_world_pass;
}

static void survey_points(const uint8_t *image, uint64_t size, const CodeReferences *references, const CodeForm *form, uint32_t form_pass,
                          int whole, const Pattern best[WIDE_SITE_COUNT], const Times times[kFormCount][WIDE_SITE_COUNT],
                          const CodeShapePlace places[kPlaceCount], CodeSurvey *survey) {
    survey->known = known_point;
    const int64_t textured = places[kPicture].at;
    for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
        const Pattern *pattern = &best[site];
        const CodeShapePlace *const place = &places[site];
        const int shaped = place->how == CODE_FOUND_NEAR || place->how == CODE_FOUND_STRUCTURE || place->how == CODE_FOUND_RELATION;
        CodePoint *const point = code_survey_point(survey, wide_site_name((WideSite)site), pattern->length != 0 || shaped, pattern->found, pattern->first,
                                                   (uint32_t)pattern->site_length);
        if (!pattern->length && !shaped) continue;
        if (pattern->length) code_survey_near(point, image, size, pattern->code, pattern->length, (uint32_t)pattern->site);
        for (size_t i = 0; !pattern->found && i < kFormCount && !point->other_form; ++i) {
            if (kForms[i] == form || times[i][site].found != 1) continue;
            point->other_form = build_of(references, kForms[i]);
            point->other_offset = times[i][site].first;
        }
        if (!pattern->found) code_survey_found(point, image, size, place, place->beside == kPicture ? "the picture function" : wide_site_name((WideSite)place->beside));
        if (point->found != 1) continue;
        const uint32_t end = point->offset + point->length;
        const int64_t target = site >= WIDE_SITE_COPY_0 ? relative(image, end) : 0;
        point->problem = meaning_problem(image, size, site, end, textured ? textured : target, target);
        if (site == WIDE_SITE_MARKER) code_survey_value(survey, "marker function", (uint32_t)target);
    }
    if (textured > 0) code_survey_value(survey, "picture function", (uint32_t)textured);
    survey_conversions(image, size, form, survey);
    const CodePoint *const engine = &survey->points[WIDE_SITE_COUNT];
    const uint32_t pass = engine->found == 1 ? world_pass_from_code(image, size, engine->offset) : 0;
    const int contradicted = pass && form_pass && pass != form_pass;
    if (form_pass && !contradicted) code_survey_value(survey, "first world render pass of the form", form_pass);
    if (pass) code_survey_value(survey, "first world render pass by the engine's conversions", pass);
    if (!whole) {
        survey->undecided = "UNRESOLVED: no form of known code fits whole, so none tells the first render pass of the world";
    } else if (!form_pass) {
        survey->undecided = "AMBIGUOUS: forms that fit equally well start the world at different render passes; the form tells no first pass";
    } else if (contradicted) {
        survey->undecided = "AMBIGUOUS: the form that fits and the engine's conversions give different first render passes of the world";
    } else {
        survey->undecided = pass ? "the first render pass of the world is the form's, and the engine's conversions agree; no check of the feature looks at it"
                                 : "the first render pass of the world comes with the form; the code found does not tell it";
    }
}

void wide_view_survey_with(const uint8_t *image, uint64_t size, const CodeReferences *references, CodeSurvey *survey) {
    static const struct {
        const char *name;
        unsigned first, count;
    } kGroups[] = {{"projection", WIDE_SITE_PROJECTION, 1},   {"screen fills", WIDE_SITE_FILL, 2},
                   {"render passes", WIDE_SITE_PASSES, 1},    {"sprite layers", WIDE_SITE_LAYER, 1},
                   {"screen copies", WIDE_SITE_COPY_0, 5},
                   {"illustrations", WIDE_SITE_ART_0, 3},     {"markers", WIDE_SITE_MARKER, 1},
                   {"camera limits", WIDE_SITE_LIMIT_FOV, 2}, {"transitions", WIDE_SITE_TILE_ROWS, 15}};
    _Static_assert(sizeof(kGroups) / sizeof(*kGroups) <= CODE_SURVEY_CHECKS && WIDE_SITE_COUNT + kConversionCount <= CODE_SURVEY_POINTS,
                   "a survey has room for every place");
    memset(survey, 0, sizeof(*survey));
    Times times[kFormCount][WIDE_SITE_COUNT] = {0};
    Pattern best[WIDE_SITE_COUNT], tried[WIDE_SITE_COUNT];
    const CodeForm *form = NULL;
    unsigned most = 0, tied = 0;
    for (size_t i = 0; i < kFormCount; ++i) {
        unsigned right = 0;
        if (!build_of(references, kForms[i])) continue;
        find_patterns(image, size, kForms[i], tried);
        for (unsigned site = 0; site < WIDE_SITE_COUNT; ++site) {
            right += tried[site].found == 1 || !tried[site].length;
            times[i][site] = (Times){tried[site].found, tried[site].first};
        }
        if (form && right < most) continue;
        if (form && right == most) {
            tied |= 1u << i;
            continue;
        }
        tied = 1u << i;
        form = kForms[i];
        most = right;
        memcpy(best, tried, sizeof(best));
    }
    if (!form) return;
    const CodeForm *const own = own_form(references, best, tied);
    if (own) form = own;
    CodeShapePlace places[kPlaceCount] = {{0}};
    find_shapes(image, size, references, best, places);
    const int whole = most == WIDE_SITE_COUNT;
    const uint32_t form_pass = !whole ? 0 : own ? own->layout.first_world_pass : shared_first_pass(form, tied);
    survey_points(image, size, references, form, form_pass, whole, best, times, places, survey);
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
        if (kBuilds[i].form == form && code_reference(references, kBuilds[i].build)) code_survey_like(survey, kBuilds[i].build);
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

void wide_view_survey(const uint8_t *image, uint64_t size, CodeSurvey *survey) { wide_view_survey_with(image, size, NULL, survey); }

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
    const int wide = view.across < 1;
    const long part = lroundf(wide ? (float)width * view.across : (float)height * view.down);
    printf("Wide view: %ld more pixels %s of the 16:9 part for the 3D world and flat colours; pictures and videos keep their size, "
           "none is cut or stretched\n", ((wide ? width : height) - part) / 2, wide ? "at each side" : "above and below");
    return 1;
}

void wide_view_remove(uint8_t *image) {
    if (!image || installed.image != image) return;
    for (size_t i = 0; i < installed.count; ++i) {
        memcpy(image + installed.sites[i].offset, installed.sites[i].original, installed.sites[i].length);
    }
    memset(&installed, 0, sizeof(installed));
}
