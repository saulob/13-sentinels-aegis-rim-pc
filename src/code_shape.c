#include "code_shape.h"

#include <stdlib.h>
#include <string.h>

enum {
    kReach = 0xc00000, /* no known executable has code behind it */
    kMostSteps = 64,
    kMostCandidates = 512,
    kWindow = 4 * kMostSteps + 8,
    kSame = 2,
    kSameValue = 3,
    kMargin = 0xc0 /* bytes read around a window, for the code around a place at its edge */
};

typedef enum { OP_FILLER = 1, OP_TRAP = 2, OP_REFERENCE = 1 << 19 } PlainOperation; /* the last: a flag, for data beside the code */

typedef struct {
    uint32_t at, op;
    int64_t value; /* the offset or number that tells it from others like it, 0 for none */
} Step;

typedef struct {
    Step *steps;
    size_t count;
} Text;

/* ------------------------------------------------------------- instructions --- */

typedef enum { NO_NUMBER, BYTE, WORD, WORD_AND_BYTE, FULL, REGISTER_WIDE, ADDRESS } Number;

typedef struct {
    uint8_t modrm, number, bad;
} Encoding;

static Encoding one_byte_encoding(uint8_t op) {
    static const uint8_t kBad[] = {0x60, 0x61, 0x62, 0x82, 0x9a, 0xc4, 0xc5, 0xce, 0xd4, 0xd5, 0xd6, 0xea};
    Encoding e = {0, NO_NUMBER, memchr(kBad, op, sizeof(kBad)) != NULL};
    if (op < 0x40) {
        e.modrm = (op & 7) < 4;
        e.number = (op & 7) == 4 ? BYTE : (op & 7) == 5 ? FULL : NO_NUMBER;
        e.bad = (op & 7) > 5;
    } else if (op >= 0x70 && op < 0x80) e.number = BYTE;
    else if (op >= 0x80 && op < 0x90) {
        e.modrm = 1;
        e.number = op == 0x81 ? FULL : op < 0x84 ? BYTE : NO_NUMBER;
        if (op == 0x82) e.number = NO_NUMBER;
    } else if (op >= 0xa0 && op < 0xa4) e.number = ADDRESS;
    else if (op >= 0xb0 && op < 0xb8) e.number = BYTE;
    else if (op >= 0xb8 && op < 0xc0) e.number = REGISTER_WIDE;
    else if ((op >= 0xd0 && op < 0xd4) || (op >= 0xd8 && op < 0xe0)) e.modrm = 1;
    else if (op >= 0xe0 && op < 0xe8) e.number = BYTE;
    else {
        switch (op) {
        case 0x63: case 0xf6: case 0xf7: case 0xfe: case 0xff: e.modrm = 1; break;
        case 0x69: case 0xc7: e.modrm = 1; e.number = FULL; break;
        case 0x6b: case 0xc0: case 0xc1: case 0xc6: e.modrm = 1; e.number = BYTE; break;
        case 0x68: case 0xa9: case 0xe8: case 0xe9: e.number = FULL; break;
        case 0x6a: case 0xa8: case 0xcd: case 0xeb: e.number = BYTE; break;
        case 0xc2: case 0xca: e.number = WORD; break;
        case 0xc8: e.number = WORD_AND_BYTE; break;
        default: break;
        }
    }
    return e;
}

static int has_register_digit(uint8_t op) {
    static const uint8_t kGroups[] = {0x80, 0x81, 0x83, 0xc0, 0xc1, 0xc6, 0xc7, 0xd0, 0xd1, 0xd2, 0xd3, 0xf6, 0xf7, 0xfe, 0xff};
    return memchr(kGroups, op, sizeof(kGroups)) != NULL;
}

static Encoding two_byte_encoding(uint8_t op) {
    static const uint8_t kPlain[] = {0x05, 0x06, 0x07, 0x08, 0x09, 0x0b, 0x0e, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x37, 0x77, 0xa0, 0xa1, 0xa2, 0xa8, 0xa9, 0xaa};
    static const uint8_t kBad[] = {0x04, 0x0a, 0x0c, 0x0f, 0x24, 0x25, 0x26, 0x27, 0x36, 0x39, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f};
    static const uint8_t kNumbered[] = {0x70, 0x71, 0x72, 0x73, 0xa4, 0xac, 0xba, 0xc2, 0xc4, 0xc5, 0xc6};
    const int jump = op >= 0x80 && op < 0x90, plain = jump || (op >= 0xc8 && op < 0xd0) || memchr(kPlain, op, sizeof(kPlain)) != NULL;
    const Encoding e = {!plain, jump ? FULL : memchr(kNumbered, op, sizeof(kNumbered)) ? BYTE : NO_NUMBER, memchr(kBad, op, sizeof(kBad)) != NULL};
    return e;
}

static int64_t signed_number(const uint8_t *at, size_t bytes) {
    uint64_t value = 0;
    memcpy(&value, at, bytes);
    const unsigned unused = 64 - 8 * (unsigned)bytes;
    return (int64_t)(value << unused) >> unused;
}

typedef struct {
    uint32_t length, op;
    int64_t value;
    int branches;
    int64_t target; /* from the instruction's start */
} Instruction;

/* Forms of one operation that a compiler picks by distance, size or register count as one operation. */
static void unify(uint8_t *map, uint8_t *op) {
    if (*map != 1) return;
    if (*op >= 0x70 && *op < 0x80) {
        *map = 2;
        *op += 0x10;
    } else if (*op == 0xeb) *op = 0xe9;
    else if (*op == 0x81) *op = 0x83;
    else if (*op >= 0x50 && *op < 0x60) *op &= 0xf8;
    else if (*op >= 0xb8 && *op < 0xc0) *op = 0xb8;
    else if (*op >= 0xb0 && *op < 0xb8) *op = 0xb0;
    else if (*op > 0x90 && *op < 0x98) *op = 0x90;
}

static int decode(const uint8_t *at, size_t available, Instruction *out) {
    enum { MOST_PREFIXES = 8, MOST_LENGTH = 15, RIP_RELATIVE = 2 };
    size_t p = 0;
    uint8_t prefix = 0, rex = 0, map = 1, vex = 0, wide = 0, word = 0;
    memset(out, 0, sizeof(*out));
    for (; p < available; ++p) {
        const uint8_t b = at[p];
        if (b == 0x66) word = 1;
        else if (b == 0xf2 || b == 0xf3) prefix = b == 0xf2 ? 3 : 2;
        else if (b != 0x2e && b != 0x36 && b != 0x3e && b != 0x26 && b != 0x64 && b != 0x65 && b != 0xf0) break;
        if (p >= MOST_PREFIXES) return 0;
    }
    if (word && !prefix) prefix = 1;
    if (p < available && (at[p] & 0xf0) == 0x40) rex = at[p++];
    if (p >= available) return 0;
    uint8_t op = at[p++];
    Encoding e;
    wide = rex >> 3 & 1;
    if ((op == 0xc4 || op == 0xc5) && !rex) {
        if (p + 2 >= available) return 0;
        if (op == 0xc5) {
            map = 2;
        } else {
            map = (uint8_t)(1 + (at[p++] & 31));
            wide = at[p] >> 7;
        }
        prefix = at[p++] & 3;
        vex = 1;
        if (map < 2 || map > 4) return 0;
        op = at[p++];
        e = two_byte_encoding(op);
        e.modrm = !(map == 2 && op == 0x77);
        e.number = map == 4 || (map == 2 && e.number == BYTE) ? BYTE : NO_NUMBER;
    } else if (op == 0x0f) {
        if (p >= available) return 0;
        op = at[p++];
        map = 2;
        if (op == 0x38 || op == 0x3a) {
            if (p >= available) return 0;
            map = op == 0x38 ? 3 : 4;
            op = at[p++];
            e = (Encoding){1, map == 4 ? BYTE : NO_NUMBER, 0};
        } else {
            e = two_byte_encoding(op);
            if (e.bad) return 0;
        }
    } else {
        prefix = 0;
        e = one_byte_encoding(op);
        if (e.bad) return 0;
    }

    uint32_t digit = 0, memory = 0;
    if (e.modrm) {
        if (p >= available) return 0;
        const uint8_t modrm = at[p++], mod = modrm >> 6, rm = modrm & 7;
        if (map == 1 && has_register_digit(op)) digit = modrm >> 3 & 7;
        if (map == 1 && (op == 0xf6 || op == 0xf7) && digit < 2) e.number = op == 0xf6 ? BYTE : FULL;
        if (mod != 3) {
            uint8_t base = rm;
            if (rm == 4) {
                if (p >= available) return 0;
                base = at[p++] & 7;
            }
            const size_t bytes = mod == 1 ? 1 : mod == 2 || base == 5 ? 4 : 0;
            if (p + bytes > available) return 0;
            if (bytes) out->value = signed_number(at + p, bytes);
            p += bytes;
            memory = !mod && rm == 5 ? RIP_RELATIVE : 1;
            const int frame = mod && base == 5 && !(rex & 1); /* a compiler puts locals wherever it likes */
            if (memory == RIP_RELATIVE || frame) out->value = 0;
        }
    }
    if (e.number) {
        const int near_branch = map == 1 && (op == 0xe8 || op == 0xe9);
        const size_t full = map == 1 && word && !near_branch ? 2 : 4;
        const size_t kBytes[] = {0, 1, 2, 3, full, wide ? 8 : word ? 2 : 4, 8}, bytes = kBytes[e.number];
        if (p + bytes > available) return 0;
        const int64_t number = signed_number(at + p, bytes);
        p += bytes;
        out->branches = (map == 1 && (near_branch || op == 0xeb || (op >= 0x70 && op < 0x80) || (op >= 0xe0 && op < 0xe4))) ||
                        (map == 2 && !vex && op >= 0x80 && op < 0x90);
        if (out->branches) out->target = (int64_t)p + number;
        else if (!out->value) out->value = number;
    }
    if (p > MOST_LENGTH) return 0;
    out->length = (uint32_t)p;
    if ((map == 1 && op == 0x90) || (map == 2 && !vex && op == 0x1f)) {
        out->op = OP_FILLER;
        out->value = 0;
        return 1;
    }
    if (map == 1 && op == 0xcc) {
        out->op = OP_TRAP;
        return 1;
    }
    unify(&map, &op);
    out->op = op | (uint32_t)map << 8 | digit << 11 | (uint32_t)(memory != 0) << 14 | (uint32_t)prefix << 15 | (uint32_t)vex << 17 |
              (uint32_t)wide << 18 | (memory == RIP_RELATIVE ? OP_REFERENCE : 0u);
    return 1;
}

static Text read_text(const uint8_t *image, uint64_t size) {
    Text text = {NULL, 0};
    size_t room = 0;
    for (uint64_t at = 0; at < size;) {
        Instruction found;
        if (!decode(image + at, (size_t)(size - at), &found)) {
            ++at;
            continue;
        }
        if (text.count == room) {
            Step *const more = realloc(text.steps, (room = room ? 2 * room : 4096) * sizeof(*more));
            if (!more) break;
            text.steps = more;
        }
        if (found.op != OP_FILLER) text.steps[text.count++] = (Step){(uint32_t)at, found.op, found.value};
        at += found.length;
    }
    return text;
}

/* ------------------------------------------------------------------ likeness --- */

typedef struct {
    Step steps[kMostSteps];
    size_t count, site; /* the step the place is in */
    uint32_t within;    /* where in that step's instruction */
    uint32_t after;     /* the bytes from the place to the instruction's end */
    int full;
} Wanted;

static int tells_apart(int64_t value) { return value <= -16 || value >= 16; }

static int worth(const Step *wanted) { return tells_apart(wanted->value) ? kSameValue : kSame; }

static Wanted read_wanted(const CodeShape *shape) {
    Wanted wanted;
    uint8_t bytes[256];
    const size_t length = shape->length < sizeof(bytes) ? shape->length : sizeof(bytes);
    memset(&wanted, 0, sizeof(wanted));
    for (size_t i = 0; i < length; ++i) bytes[i] = shape->code[i] == CODE_ANY ? 0 : (uint8_t)shape->code[i];
    for (size_t at = 0; at < length && wanted.count < kMostSteps;) {
        Instruction found;
        if (!decode(bytes + at, length - at, &found)) break;
        int open = 0;
        for (size_t i = at; i < at + found.length; ++i) open |= shape->code[i] == CODE_ANY;
        if (found.op != OP_FILLER) {
            if (at <= shape->site) wanted.site = wanted.count;
            wanted.steps[wanted.count++] = (Step){(uint32_t)at, found.op, open ? 0 : found.value};
        }
        at += found.length;
    }
    if (wanted.count) {
        const uint32_t at = wanted.steps[wanted.site].at;
        wanted.within = (uint32_t)shape->site - at;
        wanted.after = code_shape_length(bytes, length, at) - wanted.within;
    }
    for (size_t i = 0; i < wanted.count; ++i) wanted.full += worth(&wanted.steps[i]);
    return wanted;
}

static int likeness(const Step *wanted, const Step *there) {
    if (wanted->op != there->op) return -1;
    return tells_apart(wanted->value) && wanted->value == there->value ? kSameValue : kSame;
}

static int larger(int a, int b) { return a > b ? a : b; }

/* row[j] gets how well the best alignment of everything wanted with code that ends before step j agrees. None crosses a trap. */
static void align(const Wanted *wanted, const Step *steps, size_t count, int16_t *row) {
    memset(row, 0, (count + 1) * sizeof(*row));
    for (size_t i = 0; i < wanted->count; ++i) {
        int diagonal = row[0];
        const int start = -(int)(i + 1);
        row[0] = (int16_t)start;
        for (size_t j = 1; j <= count; ++j) {
            const int above = row[j];
            row[j] = steps[j - 1].op == OP_TRAP
                         ? (int16_t)start
                         : (int16_t)larger(diagonal + likeness(&wanted->steps[i], &steps[j - 1]), larger(above, row[j - 1]) - 1);
            diagonal = above;
        }
    }
}

typedef struct {
    int score;
    uint32_t place;
    size_t end;
} Candidate;

typedef struct {
    Candidate list[kMostCandidates]; /* the best first */
    size_t count;
    int unseen; /* no place that is not in the list agrees better */
} Candidates;

/* The place of a displacement when another instruction reaches the same data: the reference of the same rank, if both codes
 * have as many. */
static uint32_t same_reference(const Wanted *wanted, const uint8_t *image, uint64_t size, const Step *steps, size_t count) {
    size_t rank = 0, expected = 0, found = 0;
    uint32_t at = 0;
    if (!wanted->within || !(wanted->steps[wanted->site].op & OP_REFERENCE)) return 0;
    for (size_t i = 0; i < wanted->count; ++i) {
        if (!(wanted->steps[i].op & OP_REFERENCE)) continue;
        rank += i < wanted->site;
        ++expected;
    }
    for (size_t i = 0; i < count; ++i) {
        if (steps[i].op & OP_REFERENCE && found++ == rank) at = steps[i].at;
    }
    return found == expected ? at + code_shape_length(image, size, at) - wanted->after : 0;
}

/* The place in the alignment that ends before step `end`; 0 when the place's own instruction and the one beside it are not
 * both there, or when the code before it was destroyed. */
static uint32_t place_in(const Wanted *wanted, const uint8_t *image, uint64_t size, const Step *steps, size_t end) {
    static _Thread_local int16_t rows[kMostSteps + 1][kWindow + 1];
    const size_t begin = end > kWindow ? end - kWindow : 0, count = end - begin;
    const Step *const text = steps + begin;
    for (size_t j = 0; j <= count; ++j) rows[0][j] = 0;
    for (size_t i = 1; i <= wanted->count; ++i) {
        rows[i][0] = (int16_t)-(int)i;
        for (size_t j = 1; j <= count; ++j) {
            rows[i][j] = text[j - 1].op == OP_TRAP ? (int16_t)-(int)i
                                                   : (int16_t)larger(rows[i - 1][j - 1] + likeness(&wanted->steps[i - 1], &text[j - 1]),
                                                                     larger(rows[i - 1][j], rows[i][j - 1]) - 1);
        }
    }
    size_t matched[kMostSteps] = {0}; /* the step beside each wanted one, plus 1 */
    size_t i = wanted->count, j = count;
    while (i && j && text[j - 1].op != OP_TRAP) {
        const int alike = likeness(&wanted->steps[i - 1], &text[j - 1]);
        if (rows[i][j] == rows[i - 1][j - 1] + alike) {
            if (alike > 0) matched[i - 1] = j;
            --i;
            --j;
        } else if (rows[i][j] == rows[i - 1][j] - 1) --i;
        else --j;
    }
    const size_t site = wanted->site, there = matched[site];
    if (j && text[j - 1].op == OP_TRAP) return 0;
    if (!there) return same_reference(wanted, image, size, text + j, count - j);
    const int before = site > 0 && matched[site - 1] && matched[site - 1] + 1 == there;
    const int after = site + 1 < wanted->count && matched[site + 1] == there + 1;
    const uint32_t at = text[there - 1].at;
    if ((!before && !after) || (at && image[at - 1] == 0xcc)) return 0;
    return at + wanted->within;
}

static void collect(const Wanted *wanted, const uint8_t *image, uint64_t size, const Step *steps, size_t count, Candidates *out) {
    enum { LEVELS = kMostSteps * kSameValue + 1 };
    size_t level[LEVELS] = {0}, ends = 0;
    out->count = 0;
    out->unseen = 0;
    int16_t *const row = wanted->count ? malloc((count + 1) * sizeof(*row)) : NULL;
    if (!row) return;
    align(wanted, steps, count, row);
    for (size_t j = 1; j <= count; ++j)
        if (row[j] > 0) ++level[row[j]];
    int least = LEVELS;
    while (least > 1 && ends + level[least - 1] <= kMostCandidates) ends += level[--least];
    out->unseen = least - 1;
    for (int score = LEVELS - 1; score >= least; --score) {
        if (!level[score]) continue;
        for (size_t j = 1; j <= count; ++j) {
            if (row[j] != score) continue;
            const uint32_t place = place_in(wanted, image, size, steps, j);
            if (place) out->list[out->count++] = (Candidate){score, place, j};
        }
    }
    free(row);
}

/* ---------------------------------------------------------------- the search --- */

typedef struct {
    int margin; /* over the next best place */
    double share;
} Rule;
static const Rule kAnywhere = {3, 0.6}, kBeside = {2, 0.5};
static const double kAsGood = 0.02, kSureShare = 0.9; /* the second: of a call told by its number */

typedef struct {
    uint64_t from, to;
} Reach;

typedef struct {
    const uint8_t *image;
    uint64_t size;
    const CodeShapeSearch *search;
    CodeShapePlace *places;
    Text text;
    Wanted *wanted;           /* [form * sites + site] */
    Candidates **everywhere; /* the same, once they were looked for */
} Finder;

static int taken(const Finder *finder, uint32_t at) {
    for (size_t i = 0; i < finder->search->sites; ++i)
        if (finder->places[i].how != CODE_FOUND_NOT && finder->places[i].at == at) return 1;
    return 0;
}

static int allowed(const Finder *finder, size_t site, uint32_t at, const Reach *reach) {
    const CodeShapeSearch *search = finder->search;
    return (!reach || (at >= reach->from && at <= reach->to)) && !taken(finder, at) && (!search->fits || search->fits(search->context, site, at));
}

typedef struct {
    uint32_t at;
    int score, next, full;
} Proposal;

static Proposal best_of(const Finder *finder, size_t site, const Wanted *wanted, const Candidates *found, const Reach *reach) {
    Proposal best = {0, 0, found->unseen, wanted->full};
    size_t end = 0;
    for (size_t i = 0; i < found->count; ++i) {
        const Candidate *const one = &found->list[i];
        if (!allowed(finder, site, one->place, reach)) continue;
        if (!best.at) {
            best.at = one->place;
            best.score = one->score;
            end = one->end;
        } else if (one->place != best.at && (one->end > end ? one->end - end : end - one->end) > wanted->count + 4) {
            best.next = larger(best.next, one->score);
            break;
        }
    }
    return best;
}

/* The steps between two offsets and enough around them. */
static Text part_of(const Text *text, uint64_t from, uint64_t to) {
    from = from > kMargin ? from - kMargin : 0;
    to += kMargin;
    size_t low = 0, high = text->count;
    while (low < high) {
        const size_t middle = (low + high) / 2;
        if (text->steps[middle].at < from) low = middle + 1;
        else high = middle;
    }
    size_t end = low;
    while (end < text->count && text->steps[end].at < to) ++end;
    return (Text){text->steps + low, end - low};
}

/* `number`: only that call, counted from 1; 0 for all of them. */
static Proposal among_callers(const Finder *finder, size_t site, const Wanted *wanted, uint32_t callee, unsigned number, Candidates *scratch) {
    enum { AROUND = 0x40 };
    unsigned calls = 0;
    Proposal best = {0, 0, 0, wanted->full};
    for (uint64_t at = 0; (at = code_next_call(finder->image, finder->size, callee, at)) != UINT64_MAX; ++at) {
        if (number && ++calls != number) continue;
        const Reach here = {at, at};
        if (!allowed(finder, site, (uint32_t)at, &here)) continue;
        const Text part = part_of(&finder->text, at > AROUND ? at - AROUND : 0, at + AROUND);
        collect(wanted, finder->image, finder->size, part.steps, part.count, scratch);
        const Proposal one = best_of(finder, site, wanted, scratch, &here);
        if (!one.at) continue;
        if (one.score > best.score) {
            best.next = best.score;
            best.at = one.at;
            best.score = one.score;
        } else best.next = larger(best.next, one.score);
    }
    return best;
}

/* Where the place has to be, going by how far from a place already found every known build has it. */
static int reach_of(const Finder *finder, size_t site, Reach *reach, unsigned *beside) {
    enum { FAR = 0x1000, SLACK = 0x40 };
    const CodeShapeSearch *search = finder->search;
    int64_t nearest = FAR;
    for (size_t other = 0; other < search->places; ++other) {
        const CodeFound how = finder->places[other].how;
        if (other == site || how == CODE_FOUND_NOT || how == CODE_FOUND_CLOSED) continue;
        int64_t low = INT64_MAX, high = INT64_MIN;
        for (size_t build = 0; build < search->builds; ++build) {
            const uint32_t here = search->known(search->context, build, site), there = search->known(search->context, build, other);
            if (!here || !there) continue;
            const int64_t distance = (int64_t)here - (int64_t)there;
            low = distance < low ? distance : low;
            high = distance > high ? distance : high;
        }
        if (low > high || (low > 0) != (high > 0)) continue;
        const int64_t most = high > 0 ? high : -low;
        if (most >= nearest) continue;
        const int64_t base = finder->places[other].at, slack = SLACK + most / 4;
        const int64_t from = high > 0 ? base + (low - slack > 1 ? low - slack : 1) : base + low - slack;
        const int64_t to = high > 0 ? base + high + slack : (high + slack < -1 ? base + high + slack : base - 1);
        if (to < 0) continue;
        nearest = most;
        *reach = (Reach){from > 0 ? (uint64_t)from : 0, (uint64_t)to};
        *beside = (unsigned)other;
    }
    return nearest != FAR;
}

static int found_by_relation(CodeShapePlace *place, uint32_t at, unsigned beside, const Proposal *agrees) {
    *place = (CodeShapePlace){CODE_FOUND_RELATION, at, beside, (uint32_t)agrees->score, (uint32_t)agrees->full, 0, 0};
    return 1;
}

/* Many calls look the same; the one with the right number must still have the whole structure of a known one. */
static int look_by_number(Finder *finder, size_t site, uint32_t callee, Candidates *scratch) {
    const CodeShapeSearch *search = finder->search;
    unsigned beside = 0;
    const unsigned number = callee && search->call_number ? search->call_number(search->context, finder->places, site, &beside) : 0;
    for (size_t form = 0; number && form < search->forms; ++form) {
        const Wanted *const wanted = &finder->wanted[form * search->sites + site];
        if (wanted->count < 2) continue;
        const Proposal one = among_callers(finder, site, wanted, callee, number, scratch);
        if (one.at && one.score >= kSureShare * one.full) return found_by_relation(&finder->places[site], one.at, beside, &one);
    }
    return 0;
}

static int known_operation(const Finder *finder, size_t site, uint32_t op) {
    for (size_t form = 0; form < finder->search->forms; ++form) {
        const Wanted *const wanted = &finder->wanted[form * finder->search->sites + site];
        if (wanted->count && wanted->steps[wanted->site].op == op) return 1;
    }
    return 0;
}

static int look_by_fit(Finder *finder, size_t site, const Reach *reach, unsigned beside) {
    const CodeShapeSearch *search = finder->search;
    if (!search->fits_alone || !search->fits_alone(search->context, site)) return 0;
    static const Proposal kNoStructure = {0, 0, 0, 0};
    const Text part = part_of(&finder->text, reach->from, reach->to);
    uint32_t only = 0;
    for (size_t i = 0; i < part.count; ++i) {
        if (!known_operation(finder, site, part.steps[i].op) || !allowed(finder, site, part.steps[i].at, reach)) continue;
        if (only) return 0;
        only = part.steps[i].at;
    }
    return only ? found_by_relation(&finder->places[site], only, beside, &kNoStructure) : 0;
}

static int look_for(Finder *finder, size_t site, int beside_only, Candidates *scratch) {
    const CodeShapeSearch *search = finder->search;
    CodeShapePlace *const place = &finder->places[site];
    Reach reach = {0, 0};
    unsigned beside = 0;
    if (beside_only && !reach_of(finder, site, &reach, &beside)) return 0;
    const uint32_t callee = !beside_only && search->callee ? search->callee(search->context, site) : 0;
    const Rule rule = beside_only ? kBeside : kAnywhere;
    Proposal best = {0, 0, 0, 1};
    int several = 0;
    for (size_t form = 0; form < search->forms; ++form) {
        const size_t index = form * search->sites + site;
        const Wanted *const wanted = &finder->wanted[index];
        if (wanted->count < 2) continue;
        Proposal one;
        if (beside_only) {
            const Text part = part_of(&finder->text, reach.from, reach.to);
            collect(wanted, finder->image, finder->size, part.steps, part.count, scratch);
            one = best_of(finder, site, wanted, scratch, &reach);
        } else if (callee) {
            one = among_callers(finder, site, wanted, callee, 0, scratch);
        } else {
            if (!finder->everywhere[index]) {
                if (!(finder->everywhere[index] = malloc(sizeof(Candidates)))) continue;
                collect(wanted, finder->image, finder->size, finder->text.steps, finder->text.count, finder->everywhere[index]);
            }
            one = best_of(finder, site, wanted, finder->everywhere[index], NULL);
        }
        if (!one.at) continue;
        const double share = (double)one.score / one.full, known = (double)best.score / best.full;
        if (one.score - one.next < rule.margin || share < rule.share) {
            if (!best.at && one.score > (int)place->score)
                place->alike = one.at, place->score = (uint32_t)one.score, place->next = (uint32_t)one.next, place->full = (uint32_t)one.full;
            continue;
        }
        if (best.at && best.at != one.at && share < known + kAsGood && known < share + kAsGood) several = 1;
        else if (!best.at || share >= known + kAsGood) several = 0;
        if (!best.at || share > known) best = one;
    }
    if (!best.at) return beside_only ? look_by_fit(finder, site, &reach, beside) : look_by_number(finder, site, callee, scratch);
    const CodeFound how = several ? CODE_FOUND_NOT : beside_only ? CODE_FOUND_NEAR : CODE_FOUND_STRUCTURE;
    *place = (CodeShapePlace){how, several ? 0 : best.at, beside, (uint32_t)best.score, (uint32_t)best.full, (uint32_t)best.next, best.at};
    return !several;
}

void code_shape_find(const uint8_t *image, uint64_t size, const CodeShapeSearch *search, CodeShapePlace *places) {
    enum { ROUNDS = 6 };
    const size_t shapes = search->forms * search->sites;
    size_t open = 0;
    if (search->learn) search->learn(search->context, places);
    for (size_t site = 0; site < search->sites; ++site) open += places[site].how == CODE_FOUND_NOT;
    if (!open || !shapes) return;
    Finder finder = {image, size < kReach ? size : kReach, search, places, {NULL, 0}, NULL, NULL};
    finder.wanted = calloc(shapes, sizeof(*finder.wanted));
    finder.everywhere = calloc(shapes, sizeof(*finder.everywhere));
    Candidates *const scratch = malloc(sizeof(*scratch));
    if (finder.wanted && finder.everywhere && scratch) {
        finder.text = read_text(image, finder.size);
        for (size_t i = 0; i < shapes; ++i)
            if (search->shapes[i].code) finder.wanted[i] = read_wanted(&search->shapes[i]);
        for (int round = 0, found = 1; found && round < ROUNDS; ++round) {
            found = 0;
            for (int beside_only = 1; beside_only >= 0 && !found; --beside_only) {
                for (size_t site = 0; site < search->sites; ++site)
                    if (places[site].how == CODE_FOUND_NOT) found |= look_for(&finder, site, beside_only, scratch);
            }
            if (search->learn) search->learn(search->context, places);
        }
    }
    for (size_t i = 0; finder.everywhere && i < shapes; ++i) free(finder.everywhere[i]);
    free(finder.everywhere);
    free(finder.wanted);
    free(finder.text.steps);
    free(scratch);
}

/* ----------------------------------------------------------------- relations --- */

uint32_t code_shape_length(const uint8_t *image, uint64_t size, uint32_t at) {
    Instruction found;
    return at < size && decode(image + at, (size_t)(size - at), &found) ? found.length : 0;
}

uint32_t code_call_target(const uint8_t *image, uint64_t size, uint64_t at) {
    int32_t distance;
    if (at + 5 > size || image[at] != 0xe8) return 0;
    memcpy(&distance, image + at + 1, 4);
    const int64_t target = (int64_t)at + 5 + distance;
    return target > 0 && (uint64_t)target < size ? (uint32_t)target : 0;
}

uint64_t code_next_call(const uint8_t *image, uint64_t size, uint32_t function, uint64_t from) {
    for (uint64_t at = from; function && at + 5 <= size; ++at) {
        const uint8_t *const call = memchr(image + at, 0xe8, (size_t)(size - 4 - at));
        if (!call) break;
        at = (uint64_t)(call - image);
        if (code_call_target(image, size, at) == function) return at;
    }
    return UINT64_MAX;
}

void code_shape_entered(const uint8_t *image, uint64_t size, const CodeRange *ranges, size_t count, uint8_t *entered) {
    memset(entered, 0, count);
    if (size > kReach) size = kReach;
    for (uint64_t at = 0; at < size;) {
        Instruction found;
        if (!decode(image + at, (size_t)(size - at), &found)) {
            ++at;
            continue;
        }
        const int64_t target = (int64_t)at + found.target;
        for (size_t i = 0; found.branches && i < count; ++i)
            entered[i] |= target > (int64_t)ranges[i].offset && target < (int64_t)ranges[i].offset + (int64_t)ranges[i].length;
        at += found.length;
    }
}

void code_survey_found(CodePoint *point, const uint8_t *image, uint64_t size, const CodeShapePlace *place, const char *beside) {
    point->score = place->score;
    point->full_score = place->full;
    point->next_score = place->next;
    if (place->how != CODE_FOUND_NEAR && place->how != CODE_FOUND_STRUCTURE && place->how != CODE_FOUND_RELATION) {
        point->alike_offset = place->how == CODE_FOUND_NOT ? place->alike : 0;
        return;
    }
    point->found = 1;
    point->offset = place->at;
    point->length = code_shape_length(image, size, place->at);
    point->unchecked = 1;
    point->needs = NULL;
    point->found_by = place->how == CODE_FOUND_NEAR ? "structure beside" : place->how == CODE_FOUND_STRUCTURE ? "structure" : "relation to";
    point->found_from = place->how == CODE_FOUND_STRUCTURE ? NULL : beside;
}
