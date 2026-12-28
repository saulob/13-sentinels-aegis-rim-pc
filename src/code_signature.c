#include "code_signature.h"

#include <string.h>

int code_signature_matches(const uint8_t *at, const short *signature, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (signature[i] != CODE_ANY && at[i] != (uint8_t)signature[i]) return 0;
    }
    return 1;
}

size_t code_signature_count(const uint8_t *image, uint64_t limit, const short *signature, size_t length, uint64_t *first) {
    size_t count = 0;
    if (!length || signature[0] == CODE_ANY || limit < length) return 0;
    const uint8_t lead = (uint8_t)signature[0];
    for (uint64_t at = 0; at + length <= limit; ++at) {
        if (image[at] != lead || !code_signature_matches(image + at, signature, length)) continue;
        if (!count && first) *first = at;
        ++count;
    }
    return count;
}

static uint32_t agreeing(const uint8_t *at, const short *signature, size_t length) {
    uint32_t count = 0;
    for (size_t i = 0; i < length; ++i) count += signature[i] != CODE_ANY && at[i] == (uint8_t)signature[i];
    return count;
}

/* Only places that share four bytes in a row with the signature are compared. */
uint32_t code_signature_closest(const uint8_t *image, uint64_t limit, const short *signature, size_t length, uint32_t *at,
                                uint32_t *fixed, uint32_t *places) {
    enum { RUN = 4, MOST_RUNS = 128 };
    struct {
        uint8_t bytes[RUN];
        size_t at;
    } runs[MOST_RUNS];
    uint8_t starts[1 << 13] = {0};
    size_t run_count = 0;
    uint32_t best = 0;
    *at = *fixed = *places = 0;
    for (size_t i = 0; i < length; ++i) *fixed += signature[i] != CODE_ANY;
    for (size_t i = 0; i + RUN <= length && run_count < MOST_RUNS; ++i) {
        int solid = 1, same = 1;
        for (size_t b = 0; b < RUN; ++b) {
            solid = solid && signature[i + b] != CODE_ANY;
            same = same && signature[i + b] == signature[i];
        }
        if (!solid || same) continue;
        for (size_t b = 0; b < RUN; ++b) runs[run_count].bytes[b] = (uint8_t)signature[i + b];
        runs[run_count].at = i;
        const unsigned start = runs[run_count].bytes[0] | runs[run_count].bytes[1] << 8;
        starts[start >> 3] |= (uint8_t)(1u << (start & 7));
        ++run_count;
    }
    uint64_t last = UINT64_MAX;
    for (uint64_t offset = 0; run_count && offset + RUN <= limit; ++offset) {
        const unsigned start = image[offset] | image[offset + 1] << 8;
        if (!(starts[start >> 3] >> (start & 7) & 1)) continue;
        for (size_t r = 0; r < run_count; ++r) {
            if (memcmp(image + offset, runs[r].bytes, RUN) || offset < runs[r].at) continue;
            const uint64_t place = offset - runs[r].at;
            if (place + length > limit || place == last) continue;
            const uint32_t count = agreeing(image + place, signature, length);
            if (count > best) {
                best = count;
                *at = (uint32_t)place;
                *places = 1;
                last = place;
            } else if (count == best && place > *at) {
                ++*places;
                last = place;
            }
        }
    }
    if (best * 2 >= *fixed) return best;
    *at = *places = 0;
    return 0;
}
