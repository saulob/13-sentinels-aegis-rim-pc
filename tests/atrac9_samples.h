#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *build, *file, *sha256; // the game's version, the sound bank and the digest of the sample
    const unsigned char *data;
    size_t size;
} Atrac9Sample;

typedef void (*Atrac9SampleSeen)(const Atrac9Sample *sample);

// Reads the first ATRAC9 stream of a few sound banks in each supported version's own files, which are only read. A version
// whose files are not here is told to `missing`.
void atrac9_samples(Atrac9SampleSeen seen, void (*missing)(const char *build));

#ifdef __cplusplus
}
#endif
