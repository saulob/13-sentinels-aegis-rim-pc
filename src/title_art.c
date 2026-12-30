#include "title_art.h"

#include "title_art_pieces.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { kVersion = 0x12, kName = 0x80, kPointers = 0xb0, kHeader = kPointers + 8 * 11 };
enum { kColourSection, kUvSection, kPositionSection, kSpriteSection = 4, kElementSection = 6, kTransformSection, kKeySection,
       kLayerSection = 10 };
enum { kColourBytes = 24, kQuadBytes = 48, kSpriteBytes = 20, kElementBytes = 28, kPoints = 6 };
enum { kTransformBytes = 36, kKeyBytes = 32, kLayerBytes = 24 };
/* Fields of a sprite, of an element, of a keyframe and of a transform. */
enum { kKind = 5, kBlend = 6, kTexture = 7, kUv = 12, kColour = 14, kPosition = 16 };
enum { kFirst = 16, kCount = 22, kKeyTransform = 4, kOpacity = 35 };
enum { kTextured = 1, kBlended = 0, kAdditive = 1, kSolid = 3, kPaintingElement = 1, kPaintingSprites = 15, kCopies = 8 };
/* Each sprite is a draw of its own, and the game drops the draws that do not fit in the 32 MiB of a frame's commands. */
enum { kMostAdded = 8192 };
/* Title layers queued without the graphics card being given the new tables, after which the old ones come back. */
enum { kPatience = 90 };

/* The copied tables, in the order they lie in a copy. */
enum { kSprites, kPositions, kUvs, kColours, kTables };
static const int kSection[kTables] = {kSpriteSection, kPositionSection, kUvSection, kColourSection};
static const uint32_t kRecord[kTables] = {kSpriteBytes, kQuadBytes, kQuadBytes, kColourBytes};

/* Layout units are two canvas units. The later title layouts draw the painting at 0.88, and the first one pans it by up to
 * 30 units. */
static const float kEdge[2] = {-550, 549.5f}, kSmallestScale = 0.88f, kPan = 30;
/* Texels at a tile's border are blended with the empty ones around it. */
static const float kTexel = 1.f / 4096;

/* FNV-1a of the painting's positions and texture areas, the same in every build, language and update. */
static const uint64_t kPaintingPositions = 0xdef8f1922c1b6f70u, kPaintingAreas = 0x2355729c0f29b6deu;
static const uint64_t kHashStart = 0xcbf29ce484222325u;

typedef struct {
    uint32_t count[kTables], elements;
} Counts;

typedef struct {
    uint32_t first;
    uint16_t count;
} Range;

typedef struct {
    const uint8_t *table[kTables];
    const uint8_t *elements;
    Counts counts;
} Layout;

/* A quad to add: corners from the top left down and round. */
typedef struct {
    float at[4][2], area[4][2];
    uint8_t colour[4][4];
    uint8_t texture, light; /* light is added to what is behind it */
} Quad;

/* Records shared by every element that is cut the same way: each cut's first one, 0 before it is written. */
typedef struct {
    uint32_t areas[CUTS], positions[CUTS];
    float corner[CUTS][2];
} Shared;

typedef struct {
    uint8_t *block, *table[kTables], *source[kTables];
    Counts original, extended;
    Range *was, *now;
    uint64_t made_of; /* the original records, hashed before anything edited them here */
    uint8_t *opacity; /* of the layout's transforms, before petals were faded */
    uint32_t opacities;
    size_t bytes;
    int canvas_width, waited;
    uint64_t reads; /* when it was installed */
    TitleArtReport report;
} Copy;

/* Where the next records go. Without a copy they are only counted. */
typedef struct {
    Copy *copy;
    uint32_t next[kTables];
    Shared shared;
} Writer;

static Copy copies[kCopies];
static atomic_int held;
static TitleArtReport last;
static TitleArtCost cost;
/* After a failure the title stays the game's own at this width and wider ones. */
static struct {
    const char *why;
    int canvas_width;
} closed;

static uint16_t u16(const uint8_t *at) {
    uint16_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static uint32_t u32(const uint8_t *at) {
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static uint64_t u64(const uint8_t *at) {
    uint64_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

TitleArtReport title_art_report(void) { return last; }
TitleArtCost title_art_cost(void) { return cost; }

int title_art_section(const void *table, uint64_t *bytes) {
    const int count = atomic_load_explicit(&held, memory_order_acquire);
    for (int i = 0; table && i < count; ++i) {
        for (int k = 0; k < kTables; ++k) {
            if (copies[i].table[k] != table) continue;
            if (bytes) *bytes = (uint64_t)copies[i].extended.count[k] * kRecord[k];
            return kSection[k];
        }
    }
    return -1;
}

void title_art_reset(void) {
    for (int i = 0; i < atomic_load(&held); ++i) {
        free(copies[i].was);
        free(copies[i].now);
        free(copies[i].opacity);
    }
    memset(copies, 0, sizeof(copies));
    atomic_store(&held, 0);
    memset(&last, 0, sizeof(last));
    memset(&cost, 0, sizeof(cost));
    memset(&closed, 0, sizeof(closed));
}

/* Versions 6 and 7 count colours, areas and positions in 16 bits, version 8 in 32. */
static int counter_places(uint8_t version, uint32_t place[kTables], uint32_t *width, uint32_t *elements) {
    if (version != 6 && version != 7 && version != 8) return 0;
    const int wide = version == 8;
    place[kSprites] = 0x50;
    place[kColours] = 0x54;
    place[kUvs] = wide ? 0x58 : 0x56;
    place[kPositions] = wide ? 0x5c : 0x58;
    *width = wide ? 4 : 2;
    *elements = wide ? 0x6a : 0x62;
    return 1;
}

static const char *read_layout(const uint8_t *file, TitleArtReadable readable, Layout *layout) {
    uint32_t place[kTables], width, elements;
    if (!counter_places(file[kVersion], place, &width, &elements)) return "its version is unknown";
    Counts *const counts = &layout->counts;
    for (int k = 0; k < kTables; ++k) {
        counts->count[k] = k == kSprites || width == 4 ? u32(file + place[k]) : u16(file + place[k]);
        if (!counts->count[k] || counts->count[k] > 0x40000) return "a record count is out of range";
    }
    counts->elements = u16(file + elements);
    if (counts->elements <= kPaintingElement || counts->elements > 0x4000) return "a record count is out of range";
    for (int k = 0; k < kTables; ++k) {
        layout->table[k] = (const uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kSection[k]);
        if (!readable(layout->table[k], (uint64_t)counts->count[k] * kRecord[k])) return "a table cannot be read";
    }
    layout->elements = (const uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kElementSection);
    if (!readable(layout->elements, (uint64_t)counts->elements * kElementBytes)) return "a table cannot be read";
    return NULL;
}

static Range range_of(const Layout *layout, uint32_t element) {
    const uint8_t *const at = layout->elements + (size_t)element * kElementBytes;
    return (Range){u32(at + kFirst), u16(at + kCount)};
}

static int sound(const Layout *layout, const uint8_t *sprite) {
    return u16(sprite + kUv) < layout->counts.count[kUvs] && u16(sprite + kColour) < layout->counts.count[kColours] &&
           u32(sprite + kPosition) < layout->counts.count[kPositions];
}

static uint64_t hashed(uint64_t hash, const uint8_t *bytes, size_t size) {
    while (size--) hash = (hash ^ *bytes++) * 0x100000001b3u;
    return hash;
}

static int is_painting(const Layout *layout) {
    const Range range = range_of(layout, kPaintingElement);
    if (range.count != kPaintingSprites || (uint64_t)range.first + range.count > layout->counts.count[kSprites]) return 0;
    uint64_t positions = kHashStart, areas = kHashStart;
    for (int i = 0; i < kPaintingSprites; ++i) {
        const uint8_t *const sprite = layout->table[kSprites] + (size_t)(range.first + i) * kSpriteBytes;
        if (sprite[kKind] != kTextured || sprite[kTexture] != 0 || !sound(layout, sprite)) return 0;
        positions = hashed(positions, layout->table[kPositions] + (size_t)u32(sprite + kPosition) * kQuadBytes, kQuadBytes);
        areas = hashed(areas, layout->table[kUvs] + (size_t)u16(sprite + kUv) * kQuadBytes, kQuadBytes);
    }
    return positions == kPaintingPositions && areas == kPaintingAreas;
}

static void corners_of(const Layout *layout, int table, uint32_t index, float corners[4][2]) {
    memcpy(corners, layout->table[table] + (size_t)index * kQuadBytes + 8, 4 * 8);
}

/* A quad's record is its middle, its four corners and the first one again. */
static void write_points(uint8_t *record, const float corners[4][2]) {
    float points[kPoints][2];
    for (int axis = 0; axis < 2; ++axis) {
        points[0][axis] = (corners[0][axis] + corners[1][axis] + corners[2][axis] + corners[3][axis]) / 4;
        for (int i = 1; i < kPoints; ++i) points[i][axis] = corners[(i - 1) & 3][axis];
    }
    memcpy(record, points, kQuadBytes);
}

/* `area` and `position` are records written before, or 0 for ones of the quad's own. */
static void add_quad(Writer *to, const uint8_t *like, const Quad *quad, uint32_t area, uint32_t position) {
    const uint32_t sprite = to->next[kSprites]++;
    const int own_area = !area, own_position = !position;
    /* The colour of an area has the same place among the added records as the area. */
    if (own_area) area = to->next[kUvs]++, ++to->next[kColours];
    if (own_position) position = to->next[kPositions]++;
    if (!to->copy) return;
    uint8_t *const *const table = to->copy->table;
    const Counts *const original = &to->copy->original;
    const uint32_t colour = area - original->count[kUvs] + original->count[kColours];
    int opaque = quad->texture == 0;
    if (own_position) write_points(table[kPositions] + (size_t)position * kQuadBytes, quad->at);
    if (own_area) write_points(table[kUvs] + (size_t)area * kQuadBytes, quad->area);
    uint8_t *const colours = table[kColours] + (size_t)colour * kColourBytes;
    for (int i = 0; i < 4; ++i) opaque &= quad->colour[i][3] == 0xff;
    for (int i = 0; own_area && i < kPoints; ++i) memcpy(colours + 4 * i, quad->colour[i ? (i - 1) & 3 : 0], 4);
    for (int c = 0; own_area && c < 4; ++c)
        colours[c] = (uint8_t)((quad->colour[0][c] + quad->colour[1][c] + quad->colour[2][c] + quad->colour[3][c] + 2) / 4);
    uint8_t *const record = table[kSprites] + (size_t)sprite * kSpriteBytes;
    const uint16_t area16 = (uint16_t)area, colour16 = (uint16_t)colour;
    memcpy(record, like, kSpriteBytes);
    record[kBlend] = quad->light ? kAdditive : opaque ? kSolid : kBlended;
    record[kTexture] = quad->texture;
    memcpy(record + kUv, &area16, sizeof(area16));
    memcpy(record + kColour, &colour16, sizeof(colour16));
    memcpy(record + kPosition, &position, sizeof(position));
}

/* ------------------------------------------------------------------------------------------- the painting --- */

typedef struct {
    float low[2], high[2];           /* on the painting */
    float area_low[2], area_high[2]; /* on its texture */
} Tile;

static void read_tiles(const Layout *layout, Tile tiles[kPaintingSprites]) {
    const Range range = range_of(layout, kPaintingElement);
    for (int i = 0; i < kPaintingSprites; ++i) {
        const uint8_t *const sprite = layout->table[kSprites] + (size_t)(range.first + i) * kSpriteBytes;
        float at[4][2], area[4][2];
        corners_of(layout, kPositions, u32(sprite + kPosition), at);
        corners_of(layout, kUvs, u16(sprite + kUv), area);
        for (int axis = 0; axis < 2; ++axis) {
            tiles[i].low[axis] = at[0][axis], tiles[i].high[axis] = at[2][axis];
            tiles[i].area_low[axis] = area[0][axis], tiles[i].area_high[axis] = area[2][axis];
        }
    }
}

/* The painting's units beside its edge that a picture this wide can show. */
static float reach_for(int canvas_width) { return ((float)canvas_width / 4 + 1) / kSmallestScale + kPan - kEdge[1]; }

static float ramp(float at, float low, float high, float fade_low, float fade_high) {
    float share = 1;
    if (fade_low > 0) share = fminf(share, (at - low) / fade_low);
    if (fade_high > 0) share = fminf(share, (high - at) / fade_high);
    return fmaxf(share, 0);
}

static int sorted(float *values, int count) {
    int kept = 0;
    for (int i = 0; i < count; ++i) {
        const float value = values[i];
        int at = kept;
        while (at > 0 && values[at - 1] > value) --at;
        if (at > 0 && value - values[at - 1] < 0.01f) continue;
        if (at < kept && values[at] - value < 0.01f) continue;
        memmove(values + at + 1, values + at, (size_t)(kept - at) * sizeof(*values));
        values[at] = value;
        ++kept;
    }
    return kept;
}

static float area_at(const Tile *tile, int axis, float at) {
    const float low = tile->area_low[axis], high = tile->area_high[axis];
    const float area = low + (at - tile->low[axis]) / (tile->high[axis] - tile->low[axis]) * (high - low);
    return fminf(fmaxf(area, low + kTexel), high - kTexel);
}

/* Cuts a patch where its source crosses the painting's tiles and where its fades begin. */
static void add_patch(Writer *to, const uint8_t *like, const Tile *tiles, int right, const TitlePatch *patch, float reach) {
    enum { kMost = 4 + 2 * kPaintingSprites };
    const float width = (patch->to - patch->from) * patch->scale, height = (patch->bottom - patch->top) * patch->scale;
    const float start = patch->at, end = start + width, top = patch->top + patch->down, bottom = top + height;
    const int forward = right != patch->turned;
    float across[kMost] = {start, end, start + patch->fade_in, end - patch->fade_out}, down[kMost] = {
        top, bottom, top + patch->fade_top, bottom - patch->fade_bottom};
    int columns = 4, rows = 4;
    for (int i = 0; i < 2 * kPaintingSprites; ++i) {
        const float *const corner = i & 1 ? tiles[i / 2].high : tiles[i / 2].low;
        if (corner[0] > patch->from && corner[0] < patch->to)
            across[columns++] = start + (forward ? corner[0] - patch->from : patch->to - corner[0]) * patch->scale;
        if (corner[1] > patch->top && corner[1] < patch->bottom) down[rows++] = top + (corner[1] - patch->top) * patch->scale;
    }
    columns = sorted(across, columns);
    rows = sorted(down, rows);
    for (int c = 0; c + 1 < columns && across[c] < reach; ++c) {
        for (int r = 0; r + 1 < rows; ++r) {
            Quad quad = {.texture = 0};
            float source[4][2], middle[2] = {0, 0}, seen = 0;
            for (int i = 0; i < 4; ++i) {
                /* The corner on the left is the outer one beside the left edge. */
                const float x = across[c + ((i >= 2) == right)], y = down[r + (i == 1 || i == 2)];
                const float along = (x - start) / patch->scale;
                source[i][0] = forward ? patch->from + along : patch->to - along;
                source[i][1] = patch->top + (y - top) / patch->scale;
                middle[0] += source[i][0] / 4;
                middle[1] += source[i][1] / 4;
                quad.at[i][0] = kEdge[right] + (right ? x : -x);
                quad.at[i][1] = y;
                const float share = patch->opacity * ramp(x, start, end, patch->fade_in, patch->fade_out) *
                                    ramp(y, top, bottom, patch->fade_top, patch->fade_bottom);
                memcpy(quad.colour[i], patch->shade, 3);
                quad.colour[i][3] = (uint8_t)lrintf(255 * share);
                seen = fmaxf(seen, share);
            }
            const Tile *tile = NULL;
            for (int i = 0; i < kPaintingSprites && !tile; ++i) {
                if (middle[0] >= tiles[i].low[0] && middle[0] <= tiles[i].high[0] && middle[1] >= tiles[i].low[1] &&
                    middle[1] <= tiles[i].high[1])
                    tile = &tiles[i];
            }
            if (!tile || seen <= 0) continue;
            for (int i = 0; i < 4; ++i) {
                for (int axis = 0; axis < 2; ++axis) quad.area[i][axis] = area_at(tile, axis, source[i][axis]);
            }
            add_quad(to, like, &quad, 0, 0);
        }
    }
}

/* Beyond 32:9 the patches go on in an order, at sizes and turned so that no group of them comes back, under more haze. */
static void add_far(Writer *to, const uint8_t *like, const Tile *tiles, int right, const TitlePatch *near, float reach) {
    enum { kTurns = 7, kStep = 3, kLastHigh = 5, kLastGround = 10 };
    static const float kHigh[kTurns][2] = {{-409, -219}, {242, 397}, {-409, -300}, {242, 397},
                                           {-409, -219}, {262, 397}, {-380, -219}};
    static const float kGround[kTurns][2] = {{-371, -200}, {-550, -372}, {270, 440}, {-371, -200},
                                             {-520, -372}, {-550, -372}, {-330, -200}};
    static const float kSizes[kTurns] = {1, 1.25f, 1.1f, 1.4f, 1, 1.2f, 1.35f};
    static const float kOver = 62; /* a patch's fade, and what keeps rounding from opening a gap */
    for (int ground = 0; ground < 2; ++ground) {
        TitlePatch patch = near[ground ? kLastGround : kLastHigh];
        for (int n = 0;; ++n) {
            patch.at += (patch.to - patch.from) * patch.scale - kOver;
            if (patch.at >= reach) break;
            const float *const source = (ground ? kGround : kHigh)[(kStep * n + right) % kTurns];
            patch.from = source[0];
            patch.to = source[1];
            patch.scale = ground ? 1 : kSizes[n % kTurns];
            patch.turned = (n + n / kTurns) & 1;
            add_patch(to, like, tiles, right, &patch, reach);
        }
    }
    TitlePatch haze = near[kTitleHaze];
    haze.scale = 2.4f;
    haze.fade_in = haze.fade_out = 300;
    haze.fade_top = 60;
    haze.fade_bottom = 100;
    haze.opacity = 0.7f;
    haze.at = 620;
    for (int n = 0; haze.at < reach; ++n, haze.at += 400) {
        haze.down = n & 1 ? 150 : 60;
        haze.turned = n & 1;
        add_patch(to, like, tiles, right, &haze, reach);
    }
}

static void add_painting(const Layout *layout, Writer *to, int canvas_width) {
    Tile tiles[kPaintingSprites];
    read_tiles(layout, tiles);
    const uint8_t *const like = layout->table[kSprites] + (size_t)range_of(layout, kPaintingElement).first * kSpriteBytes;
    const float reach = reach_for(canvas_width);
    for (int right = 0; right < 2; ++right) {
        const TitlePatch *const near = right ? kTitleRight : kTitleLeft;
        for (int i = 0; i < kTitlePatches; ++i) add_patch(to, like, tiles, right, &near[i], reach);
        add_far(to, like, tiles, right, near, reach);
    }
}

/* --------------------------------------------------------------------------------------------- the rubble --- */

static float texels(uint8_t texture) { return texture & 1 ? 2048 : 4096; }

/* Which cut sprite this is, or -1; `corner` gets the place of its first corner. */
static int cut_of(const Layout *layout, const uint8_t *sprite, float corner[2]) {
    if (sprite[kKind] != kTextured || !sound(layout, sprite)) return -1;
    float area[4][2], at[4][2];
    corners_of(layout, kUvs, u16(sprite + kUv), area);
    for (int cut = 0; cut < CUTS; ++cut) {
        const TitleCut *const known = &kTitleCuts[cut];
        const float size = texels(known->texture);
        if (sprite[kTexture] != known->texture || fabsf(area[0][0] * size - known->u) > 0.5f ||
            fabsf(area[0][1] * size - known->v) > 0.5f)
            continue;
        corners_of(layout, kPositions, u32(sprite + kPosition), at);
        memcpy(corner, at[0], sizeof(at[0]));
        return isfinite(corner[0]) && isfinite(corner[1]) ? cut : -1;
    }
    return -1;
}

static void add_pieces(const Layout *layout, Writer *to, const uint8_t *like, int cut, const float corner[2]) {
    static const uint8_t kPlain[4] = {0xff, 0xff, 0xff, 0xff};
    const uint8_t *const tint = cut == CUT_GLOW ? layout->table[kColours] + (size_t)u16(like + kColour) * kColourBytes : kPlain;
    Shared *const shared = &to->shared;
    if (memcmp(shared->corner[cut], corner, sizeof(shared->corner[cut]))) shared->positions[cut] = 0;
    uint32_t area = shared->areas[cut], position = shared->positions[cut];
    if (!area) shared->areas[cut] = to->next[kUvs];
    if (!position) shared->positions[cut] = to->next[kPositions];
    memcpy(shared->corner[cut], corner, sizeof(shared->corner[cut]));
    for (size_t i = 0; i < sizeof(kTitlePieces) / sizeof(*kTitlePieces); ++i) {
        const TitlePiece *const piece = &kTitlePieces[i];
        if (piece->cut != cut) continue;
        Quad quad = {.texture = piece->texture, .light = cut == CUT_GLOW};
        for (int k = 0; k < 4; ++k) {
            quad.at[k][0] = corner[0] + piece->x[k];
            quad.at[k][1] = corner[1] + piece->y[k];
            quad.area[k][0] = piece->u[k] / texels(piece->texture);
            quad.area[k][1] = piece->v[k] / texels(piece->texture);
            for (int c = 0; c < 4; ++c) quad.colour[k][c] = (uint8_t)((c < 3 ? piece->shade[k >= 2] : piece->opacity[k]) * tint[c] / 255);
        }
        add_quad(to, like, &quad, area, position);
        if (area) ++area;
        if (position) ++position;
    }
}

/* The element's range anew at the end of the sprites, what is added under the originals. Gives how many were added. */
static int extend_element(const Layout *layout, Writer *to, uint32_t element, int canvas_width) {
    const Range range = range_of(layout, element);
    if (!range.count || (uint64_t)range.first + range.count > layout->counts.count[kSprites]) return 0;
    const uint8_t *const sprites = layout->table[kSprites] + (size_t)range.first * kSpriteBytes;
    const uint32_t first = to->next[kSprites];
    if (element == kPaintingElement) add_painting(layout, to, canvas_width);
    for (uint32_t i = 0; element != kPaintingElement && i < range.count; ++i) {
        const uint8_t *const sprite = sprites + (size_t)i * kSpriteBytes;
        float corner[2];
        const int cut = cut_of(layout, sprite, corner);
        if (cut >= 0) add_pieces(layout, to, sprite, cut, corner);
    }
    const uint32_t added = to->next[kSprites] - first;
    if (!added) return 0;
    if (to->copy) {
        memcpy(to->copy->table[kSprites] + (size_t)to->next[kSprites] * kSpriteBytes, sprites, (size_t)range.count * kSpriteBytes);
        to->copy->now[element] = (Range){first, (uint16_t)(range.count + added)};
    }
    to->next[kSprites] += range.count;
    return (int)added;
}

/* ------------------------------------------------------------------------------------------ the particles --- */

/* A petal's way starts and ends just outside 16:9. In a wider picture it would pop in and out there, so the keyframes that lie
 * outside with the ones next to them fade it. What 16:9 shows of it stays. */
typedef struct {
    uint8_t *transforms;
    const uint8_t *keys, *layers;
    uint32_t transform_count, key_count, layer_count;
} Motion;

static int read_motion(const uint8_t *file, TitleArtReadable readable, Motion *motion) {
    const int wide = file[kVersion] == 8;
    *motion = (Motion){(uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kTransformSection),
                       (const uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kKeySection),
                       (const uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kLayerSection),
                       u16(file + (wide ? 0x66 : 0x5e)), u16(file + (wide ? 0x68 : 0x60)), u16(file + (wide ? 0x6e : 0x66))};
    return motion->transform_count && motion->key_count && motion->layer_count &&
           readable(motion->transforms, (uint64_t)motion->transform_count * kTransformBytes) &&
           readable(motion->keys, (uint64_t)motion->key_count * kKeyBytes) &&
           readable(motion->layers, (uint64_t)motion->layer_count * kLayerBytes);
}

/* How far outside 16:9 a keyframe draws its petal, below 0 when it does not or when it is no petal. */
static float outside(const Layout *layout, const Motion *motion, uint32_t key) {
    static const float kInside = 480, kLargest = 40;
    const uint8_t *const at = motion->keys + (size_t)key * kKeyBytes;
    const uint32_t element = u32(at), transform = u16(at + kKeyTransform);
    if (element >= layout->counts.elements || transform >= motion->transform_count) return -1;
    const Range range = range_of(layout, element);
    if (range.count != 1 || range.first >= layout->counts.count[kSprites]) return -1;
    if (layout->table[kSprites][(size_t)range.first * kSpriteBytes + kKind] != kTextured) return -1;
    float bounds[4], moved[8];
    memcpy(bounds, layout->elements + (size_t)element * kElementBytes, sizeof(bounds));
    memcpy(moved, motion->transforms + (size_t)transform * kTransformBytes, sizeof(moved));
    const float reach = fmaxf(hypotf(bounds[0], bounds[1]), hypotf(bounds[2], bounds[3])) * fmaxf(fabsf(moved[6]), fabsf(moved[7]));
    return reach <= kLargest ? fabsf(moved[0]) - reach - kInside : -1;
}

static int keep_opacities(const Motion *motion, Copy *copy) {
    free(copy->opacity);
    copy->opacities = 0;
    copy->opacity = malloc(motion->transform_count);
    if (!copy->opacity) return 0;
    copy->opacities = motion->transform_count;
    for (uint32_t t = 0; t < motion->transform_count; ++t)
        copy->opacity[t] = motion->transforms[(size_t)t * kTransformBytes + kOpacity];
    return 1;
}

/* Gives how many keyframes fade, -1 without memory. `file` keeps its own table: these bytes lie in the loaded layout. */
static int fade_particles(const Layout *layout, const Motion *motion, Copy *copy) {
    enum { kUnused = 0xfe, kKept = 0xff, kFewestKeys = 20 };
    uint8_t *const share = malloc((size_t)motion->transform_count * 2), *const full = share + motion->transform_count;
    if (!share) return -1;
    if (!keep_opacities(motion, copy)) return free(share), -1;
    memset(share, kUnused, motion->transform_count);
    for (uint32_t l = 0; l < motion->layer_count; ++l) {
        const uint8_t *const layer = motion->layers + (size_t)l * kLayerBytes;
        const uint32_t first = u16(layer), count = u16(layer + 2);
        if (first + count > motion->key_count) continue;
        uint32_t lead = 0, tail = 0;
        if (count >= kFewestKeys) {
            while (lead < count && outside(layout, motion, first + lead) >= 0) ++lead;
            while (tail < count - lead && outside(layout, motion, first + count - 1 - tail) >= 0) ++tail;
        }
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t transform = u16(motion->keys + (size_t)(first + k) * kKeyBytes + kKeyTransform);
            if (transform >= motion->transform_count || share[transform] == kKept) continue;
            const uint32_t back = count - 1 - k, run = k < lead ? lead : back < tail ? tail : 0, step = k < lead ? k : back;
            if (run < 2 || step == run - 1) {
                share[transform] = kKept;
                continue;
            }
            const uint32_t inner = k < lead ? first + lead - 1 : first + count - tail;
            const uint32_t like = u16(motion->keys + (size_t)inner * kKeyBytes + kKeyTransform);
            const uint8_t wanted = (uint8_t)(step * 0xfd / (run - 1));
            if (wanted >= share[transform] || like >= motion->transform_count) continue;
            share[transform] = wanted;
            full[transform] = motion->transforms[(size_t)like * kTransformBytes + kOpacity];
        }
    }
    int faded = 0;
    for (uint32_t t = 0; t < motion->transform_count; ++t) {
        if (share[t] == kKept || share[t] == kUnused) continue;
        motion->transforms[(size_t)t * kTransformBytes + kOpacity] = (uint8_t)(full[t] * share[t] / 0xfd);
        ++faded;
    }
    free(share);
    return faded;
}

/* --------------------------------------------------------------------------------------------- the copies --- */

static uint64_t records_of(const Layout *layout) {
    uint64_t hash = kHashStart;
    for (int k = 0; k < kTables; ++k) hash = hashed(hash, layout->table[k], (size_t)layout->counts.count[k] * kRecord[k]);
    return hash;
}

static void take_records(const Layout *layout, Copy *copy) {
    for (int k = 0; k < kTables; ++k) memcpy(copy->table[k], layout->table[k], (size_t)layout->counts.count[k] * kRecord[k]);
}

/* Every added sprite names records that are there. */
static int whole(const Copy *copy) {
    const Layout made = {{copy->table[0], copy->table[1], copy->table[2], copy->table[3]}, NULL, copy->extended};
    for (uint32_t e = 0; e < copy->original.elements; ++e) {
        const Range was = copy->was[e], now = copy->now[e];
        if (now.first == was.first) continue;
        if (now.count < was.count || (uint64_t)now.first + now.count > copy->extended.count[kSprites]) return 0;
        for (uint32_t i = 0; i < (uint32_t)(now.count - was.count); ++i) {
            if (!sound(&made, copy->table[kSprites] + (size_t)(now.first + i) * kSpriteBytes)) return 0;
        }
    }
    return 1;
}

static const char *build(const Layout *layout, int canvas_width, const TitleArtMemory *memory, Copy *copy) {
    const Counts *const counts = &layout->counts;
    copy->canvas_width = canvas_width;
    copy->original = copy->extended = *counts;
    copy->was = calloc(counts->elements, sizeof(*copy->was));
    copy->now = calloc(counts->elements, sizeof(*copy->now));
    if (!copy->was || !copy->now) return "there is no memory for it";
    Writer counted = {0};
    memcpy(counted.next, counts->count, sizeof(counted.next));
    for (uint32_t e = 0; e < counts->elements; ++e) {
        copy->was[e] = copy->now[e] = range_of(layout, e);
        const int added = extend_element(layout, &counted, e, canvas_width);
        if (!added) continue;
        if (copy->was[e].count + added > UINT16_MAX) return "an element would hold too many sprites";
        ++copy->report.elements;
        *(e == kPaintingElement ? &copy->report.painting : &copy->report.foreground) += added;
    }
    if (copy->report.painting + copy->report.foreground > kMostAdded) return "it would take more draws than a frame holds";
    memcpy(copy->extended.count, counted.next, sizeof(counted.next));
    copy->report.sprites = counts->count[kSprites];
    copy->report.extended = copy->extended.count[kSprites];
    for (int k = kPositions; k < kTables; ++k) {
        if (copy->extended.count[k] > UINT16_MAX) return "its records would outgrow their numbers";
    }

    size_t offset[kTables], size = 0;
    for (int k = 0; k < kTables; ++k) {
        offset[k] = size;
        size += ((size_t)copy->extended.count[k] * kRecord[k] + 15) & ~(size_t)15;
    }
    copy->block = memory->take ? memory->take(size) : NULL;
    if (!copy->block) return "there is no memory for it that the graphics card reads";
    if (!memory->drawable || !memory->drawable(copy->block, size)) return "the graphics card could not read its memory";
    for (int k = 0; k < kTables; ++k) copy->table[k] = copy->block + offset[k];
    take_records(layout, copy);
    copy->made_of = records_of(layout);
    Writer written = {.copy = copy};
    memcpy(written.next, counts->count, sizeof(written.next));
    for (uint32_t e = 0; e < counts->elements; ++e) extend_element(layout, &written, e, canvas_width);
    copy->bytes = size + 2 * counts->elements * sizeof(Range);
    if (memcmp(written.next, counted.next, sizeof(written.next)) || !whole(copy)) return "its records do not fit together";
    return NULL;
}

/* Whether a copy was made of exactly this layout: another build, language or update has other records. */
static int made_from(const Copy *copy, const Layout *layout, uint64_t records, int canvas_width) {
    if (copy->canvas_width != canvas_width || memcmp(&copy->original, &layout->counts, sizeof(Counts))) return 0;
    for (uint32_t e = 0; e < layout->counts.elements; ++e) {
        const Range range = range_of(layout, e);
        if (range.first != copy->was[e].first || range.count != copy->was[e].count) return 0;
    }
    return copy->made_of == records;
}

/* Every step leaves the layout readable: the new tables begin with the old records and are set before the larger
 * counts, and an element's new first sprite, set before its count, starts a range that is already there. */
static void point_at(uint8_t *file, uint8_t *const table[kTables]) {
    for (int k = 0; k < kTables; ++k) {
        __atomic_store_n((uint64_t *)(void *)(file + kPointers + 8 * kSection[k]), (uint64_t)(uintptr_t)table[k], __ATOMIC_RELEASE);
    }
}

static void write_counts(uint8_t *file, const Counts *counts) {
    uint32_t place[kTables], width, elements_count;
    counter_places(file[kVersion], place, &width, &elements_count);
    for (int k = 0; k < kTables; ++k) {
        const uint32_t count = counts->count[k];
        const uint16_t narrow = (uint16_t)count;
        if (k == kSprites || width == 4) memcpy(file + place[k], &count, sizeof(count));
        else memcpy(file + place[k], &narrow, sizeof(narrow));
    }
}

static void install(uint8_t *file, const Copy *copy) {
    point_at(file, copy->table);
    write_counts(file, &copy->extended);
    uint8_t *const elements = (uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kElementSection);
    for (uint32_t e = 0; e < copy->original.elements; ++e) {
        if (copy->now[e].first == copy->was[e].first) continue;
        uint8_t *const at = elements + (size_t)e * kElementBytes;
        __atomic_store_n((uint32_t *)(void *)(at + kFirst), copy->now[e].first, __ATOMIC_RELEASE);
        __atomic_store_n((uint16_t *)(void *)(at + kCount), copy->now[e].count, __ATOMIC_RELEASE);
    }
}

/* The same steps back, and what was edited in the copy since goes with it. */
static void withdraw(uint8_t *file, const Copy *copy) {
    uint8_t *const elements = (uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kElementSection);
    uint8_t *const transforms = (uint8_t *)(uintptr_t)u64(file + kPointers + 8 * kTransformSection);
    for (int k = 0; k < kTables; ++k) memcpy(copy->source[k], copy->table[k], (size_t)copy->original.count[k] * kRecord[k]);
    for (uint32_t e = 0; e < copy->original.elements; ++e) {
        if (copy->now[e].first == copy->was[e].first) continue;
        uint8_t *const at = elements + (size_t)e * kElementBytes;
        __atomic_store_n((uint16_t *)(void *)(at + kCount), copy->was[e].count, __ATOMIC_RELEASE);
        __atomic_store_n((uint32_t *)(void *)(at + kFirst), copy->was[e].first, __ATOMIC_RELEASE);
    }
    write_counts(file, &copy->original);
    point_at(file, copy->source);
    for (uint32_t t = 0; t < copy->opacities; ++t) transforms[(size_t)t * kTransformBytes + kOpacity] = copy->opacity[t];
}

static TitleArtResult refused(const char *why) {
    last = (TitleArtReport){.refusal = why};
    return TITLE_ART_REFUSED;
}

static TitleArtResult closing(const char *why, int canvas_width) {
    if (!closed.why || canvas_width < closed.canvas_width) closed.canvas_width = canvas_width;
    closed.why = why;
    return refused(why);
}

static TitleArtResult shown(const Layout *layout, uint8_t *file, const TitleArtMemory *memory, Copy *copy) {
    Motion motion;
    for (int k = 0; k < kTables; ++k) copy->source[k] = (uint8_t *)(uintptr_t)layout->table[k];
    copy->waited = 0;
    copy->report.confirmed = !memory->reads;
    copy->reads = memory->reads ? memory->reads() : 0;
    copy->opacities = 0;
    install(file, copy);
    last = copy->report;
    if (read_motion(file, memory->readable, &motion)) last.particles = fade_particles(layout, &motion, copy);
    copy->report.particles = last.particles;
    return TITLE_ART_SHOWN;
}

static TitleArtResult still_shown(uint8_t *file, const TitleArtMemory *memory, Copy *copy) {
    if (!copy->report.confirmed) {
        copy->report.confirmed = !memory->reads || memory->reads() != copy->reads;
        if (!copy->report.confirmed && ++copy->waited > kPatience) {
            withdraw(file, copy);
            return closing("the graphics card was never given the wider layout", copy->canvas_width);
        }
    }
    last = copy->report;
    return TITLE_ART_SHOWN;
}

static Copy *copy_in(const uint8_t *file) {
    const uint64_t sprites = u64(file + kPointers + 8 * kSpriteSection);
    const int count = atomic_load(&held);
    for (int i = 0; i < count; ++i) {
        if ((uint64_t)(uintptr_t)copies[i].table[kSprites] == sprites) return &copies[i];
    }
    return NULL;
}

TitleArtResult title_art_show(uint8_t *file, const uint8_t *element, int canvas_width, const TitleArtMemory *memory) {
    if (canvas_width <= 1920 || !file || !element || !memory->readable(file, kHeader)) return TITLE_ART_OTHER;
    if (memcmp(file, "FMBS", 4) || memcmp(file + kName, "title.mbs", sizeof("title.mbs"))) return TITLE_ART_OTHER;
    if ((uint64_t)(uintptr_t)element != u64(file + kPointers + 8 * kElementSection) + kPaintingElement * kElementBytes)
        return TITLE_ART_OTHER;
    Copy *const own = copy_in(file);
    if (own) return still_shown(file, memory, own);
    if (closed.why && canvas_width >= closed.canvas_width) return refused(closed.why);

    Layout layout;
    const char *why = read_layout(file, memory->readable, &layout);
    if (why) return refused(why);
    if (!is_painting(&layout)) return refused("its painting is not the one known");

    const int count = atomic_load(&held);
    const uint64_t records = records_of(&layout);
    for (int i = 0; i < count; ++i) {
        if (!made_from(&copies[i], &layout, records, canvas_width)) continue;
        take_records(&layout, &copies[i]); /* drops what was edited for the layout before */
        ++cost.reused;
        return shown(&layout, file, memory, &copies[i]);
    }
    if (count == kCopies) return refused("too many different title layouts were loaded");
    Copy copy = {0};
    why = build(&layout, canvas_width, memory, &copy);
    if (why) {
        free(copy.was);
        free(copy.now);
        return closing(why, canvas_width);
    }
    copies[count] = copy;
    atomic_store_explicit(&held, count + 1, memory_order_release);
    ++cost.made;
    cost.bytes += copy.bytes;
    return shown(&layout, file, memory, &copies[count]);
}
