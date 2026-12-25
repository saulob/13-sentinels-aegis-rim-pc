#include "tsr_resolution.h"

#include <stdio.h>
#include <string.h>

const TsrResolution tsr_resolutions[TSR_RESOLUTION_COUNT] = {
    {"native", "Native (1080p)", 1920, 1080, 0}, {"480p", "480p", 854, 480, 0},
    {"720p", "720p", 1280, 720, 0},              {"1440p", "1440p", 2560, 1440, 1},
    {"1800p", "1800p", 3200, 1800, 1},           {"4K", "4K", 3840, 2160, 1},
};

int tsr_resolution_index(const char *key) {
    for (int i = 0; key && i < TSR_RESOLUTION_COUNT; ++i)
        if (!strcmp(key, tsr_resolutions[i].key)) return i;
    return 0;
}

static int fail(char *error, size_t size, const char *what, uint32_t offset) {
    snprintf(error, size, "render resolution patch: %s at image offset 0x%x", what, (unsigned)offset);
    return 0;
}

/* complete, partial or not found: how many sites hold their original instruction. */
static int refuse_sites(char *error, size_t size, const char *what, uint32_t offset, size_t matching, size_t count) {
    snprintf(error, size, "render resolution patch: %s (%zu of %zu sites match): %s at image offset 0x%x",
             matching == 0 ? "not found" : "partial", matching, count, what, (unsigned)offset);
    return 0;
}

int tsr_check_resolution(const unsigned char *image, uint64_t image_size, const TsrResolutionSite *sites, size_t count,
                         char *error, size_t error_size) {
    size_t matching = 0;
    const TsrResolutionSite *first_bad = NULL;
    const char *first_what = NULL;
    for (size_t i = 0; i < count; ++i) {
        const TsrResolutionSite *site = &sites[i];
        const uint64_t end = (uint64_t)site->offset + site->opcode_length + 4;
        const char *what = NULL;
        if (end > image_size) {
            what = "site outside the image";
        } else {
            const unsigned char *at = image + site->offset;
            uint32_t current;
            memcpy(&current, at + site->opcode_length, 4);
            if (memcmp(at, site->opcode, site->opcode_length) || current != site->value) what = "unexpected instruction";
        }
        if (!what) {
            ++matching;
        } else if (!first_bad) {
            first_bad = site;
            first_what = what;
        }
    }
    if (first_bad) return refuse_sites(error, error_size, first_what, first_bad->offset, matching, count);
    for (size_t i = 0; i < count; ++i)
        for (size_t j = i + 1; j < count; ++j) {
            const uint32_t a = sites[i].offset, b = sites[j].offset;
            if (a < b + sites[j].opcode_length + 4u && b < a + sites[i].opcode_length + 4u)
                return fail(error, error_size, "overlapping sites", b);
        }
    return 1;
}

int tsr_apply_resolution(unsigned char *image, uint64_t image_size, const TsrResolutionSite *sites, size_t count,
                         const TsrResolution *resolution, char *error, size_t error_size) {
    if (!tsr_check_resolution(image, image_size, sites, count, error, error_size)) return 0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t value = (uint32_t)(sites[i].height ? resolution->height : resolution->width);
        memcpy(image + sites[i].offset + sites[i].opcode_length, &value, 4);
    }
    return 1;
}
