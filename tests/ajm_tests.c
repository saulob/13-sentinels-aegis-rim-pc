/* Ajm (ATRAC9) contexts, instances and batches through their exports, with batches built by the same builder exports
 * the game uses: slot allocation and release, pending batches, exhaustion, malformed batches, error codes, and decoding of
 * the game's own streams. */
#include "runtime_ajm.c"
#include <math.h>

#include "atrac9_samples.h"

static int checks, failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; i < count; ++i) if (!strcmp(table[i].name, name)) return (uintptr_t)table[i].function;
    return 0;
}

static size_t pending_batches(void) {
    size_t n = 0;
    for (int i = 0; i < MAX_BATCHES; ++i) n += batches[i].used != 0;
    return n;
}
static uint32_t reset_batch(unsigned char *buffer, uint32_t instance, SidebandResult *result) {
    unsigned char *end = job_control(buffer, instance, UINT64_C(1) << 13, NULL, 0, result, sizeof(*result), NULL);
    return (uint32_t)(end - buffer);
}

static void test_context_and_instances(uint32_t *ctx, uint32_t *instance) {
    uint32_t id = 0;
    CHECK(ajm_initialize(1, &id) == ERR_INVALID_PARAMETER);
    CHECK(ajm_initialize(0, NULL) == ERR_INVALID_PARAMETER);
    CHECK(ajm_initialize(0, &id) == 0 && id >= 1);
    CHECK(ajm_instance_create(id, CODEC_AT9, 1, instance) == ERR_NOT_REGISTERED);
    CHECK(ajm_module_register(id, CODEC_AT9, 0) == 0);
    CHECK(ajm_module_register(id, CODEC_AT9, 0) == ERR_ALREADY_REGISTERED);
    CHECK(ajm_module_register(id, 24, 0) == ERR_INVALID_PARAMETER);
    CHECK(ajm_instance_create(id, CODEC_AT9, 0, instance) == ERR_WRONG_REVISION);
    CHECK(ajm_instance_create(id, CODEC_AT9, 1 | (7 << 7), instance) == ERR_INVALID_PARAMETER);
    CHECK(ajm_instance_create(id, CODEC_AT9, 1 | (FORMAT_FLOAT << 7) | (2 << 3), instance) == 0);
    CHECK(ajm_instance_codec(*instance) == CODEC_AT9);
    CHECK(ajm_instance_create(id + 1, CODEC_AT9, 1, instance + 1) == ERR_INVALID_CONTEXT);
    *ctx = id;
}

static void test_batch_lifecycle(uint32_t ctx, uint32_t instance) {
    unsigned char buffer[256];
    SidebandResult result = {-1, -1};
    uint32_t size = reset_batch(buffer, instance, &result);
    BatchError error;
    uint32_t batch = 0;
    size_t jobs_before = jobs_run, pending_before = pending_batches();
    CHECK(ajm_batch_start(ctx, buffer, size, 0, &error, &batch) == 0);
    CHECK(batch >= 1 && batch <= MAX_BATCHES);
    CHECK(jobs_run == jobs_before + 1);
    CHECK(result.result == 0);
    CHECK(pending_batches() == pending_before + 1);
    CHECK(ajm_batch_cancel(ctx, batch) == 0);
    CHECK(ajm_batch_wait(ctx, batch, 0, &error) == 0);
    CHECK(pending_batches() == pending_before);
    CHECK(ajm_batch_wait(ctx, batch, 0, &error) == ERR_INVALID_BATCH);
    CHECK(ajm_batch_cancel(ctx, batch) == ERR_INVALID_BATCH);
    CHECK(ajm_batch_wait(ctx, 0, 0, &error) == ERR_INVALID_BATCH);
    CHECK(ajm_batch_wait(ctx, MAX_BATCHES + 1, 0, &error) == ERR_INVALID_BATCH);
    CHECK(ajm_batch_wait(ctx + 1, 1, 0, &error) == ERR_INVALID_CONTEXT);

    const uint64_t note = 0x1122334455667788;
    unsigned char *end = job_inline(buffer, &note, sizeof(note), NULL);
    end = job_control(end, instance, UINT64_C(1) << 13, NULL, 0, &result, sizeof(result), NULL);
    CHECK(ajm_batch_start(ctx, buffer, (uint32_t)(end - buffer), 0, &error, &batch) == 0);
    CHECK(ajm_batch_wait(ctx, batch, 0, &error) == 0);
}

/* Slots are only freed by a wait: a game that never waits runs out, and gets them back once it does. */
static void test_slot_exhaustion(uint32_t ctx, uint32_t instance) {
    unsigned char buffer[256];
    SidebandResult result;
    uint32_t size = reset_batch(buffer, instance, &result);
    BatchError error;
    uint32_t ids[MAX_BATCHES];
    int started = 1;
    for (int i = 0; i < MAX_BATCHES; ++i) if (ajm_batch_start(ctx, buffer, size, 0, &error, &ids[i])) started = 0;
    CHECK(started);
    CHECK(pending_batches() == MAX_BATCHES);
    uint32_t extra = 0;
    CHECK(ajm_batch_start(ctx, buffer, size, 0, &error, &extra) == ERR_OUT_OF_RESOURCES);
    int waited = 1;
    for (int i = 0; i < MAX_BATCHES; ++i) if (ajm_batch_wait(ctx, ids[i], 0, &error)) waited = 0;
    CHECK(waited);
    CHECK(pending_batches() == 0);
    CHECK(ajm_batch_start(ctx, buffer, size, 0, &error, &extra) == 0);
    CHECK(ajm_batch_wait(ctx, extra, 0, &error) == 0);
}

static void test_malformed_batches(uint32_t ctx, uint32_t instance) {
    unsigned char buffer[256];
    SidebandResult result;
    uint32_t size = reset_batch(buffer, instance, &result);
    BatchError error;
    uint32_t batch = 0;
    size_t pending_before = pending_batches();
    CHECK(ajm_batch_start(ctx, buffer, size - 4, 0, &error, &batch) == ERR_MALFORMED_BATCH);
    Chunk bogus = {header(IDENT_JOB, instance), 8};
    uint64_t junk = UINT64_C(0x3f);
    memcpy(buffer, &bogus, sizeof(bogus));
    memcpy(buffer + sizeof(bogus), &junk, sizeof(junk));
    memset(&error, 0, sizeof(error));
    CHECK(ajm_batch_start(ctx, buffer, 16, 0, &error, &batch) == ERR_MALFORMED_BATCH);
    CHECK(error.error_code == ERR_MALFORMED_BATCH && error.command_offset == 0);
    Chunk overrun = {header(IDENT_JOB, instance), 4096};
    memcpy(buffer, &overrun, sizeof(overrun));
    CHECK(ajm_batch_start(ctx, buffer, 16, 0, &error, &batch) == ERR_MALFORMED_BATCH);
    CHECK(pending_batches() == pending_before);
    CHECK(ajm_batch_start(ctx + 1, buffer, 16, 0, &error, &batch) == ERR_INVALID_CONTEXT);
}

static void test_destroyed_instance(uint32_t ctx, uint32_t instance) {
    CHECK(ajm_instance_destroy(ctx, instance) == 0);
    CHECK(ajm_instance_destroy(ctx, instance) == ERR_INVALID_INSTANCE);
    unsigned char buffer[256];
    SidebandResult result = {0, 0};
    uint32_t size = reset_batch(buffer, instance, &result);
    BatchError error;
    uint32_t batch = 0;
    CHECK(ajm_batch_start(ctx, buffer, size, 0, &error, &batch) == 0);
    CHECK((uint32_t)result.result == (RESULT_FATAL | RESULT_INVALID_PARAMETER));
    CHECK(ajm_batch_wait(ctx, batch, 0, &error) == 0);
}

static void test_finalize(uint32_t ctx) {
    uint32_t instance = 0;
    CHECK(ajm_instance_create(ctx, CODEC_AT9, 1, &instance) == 0);
    CHECK(ajm_module_unregister(ctx, CODEC_AT9) == 0);
    CHECK(ajm_module_unregister(ctx, CODEC_AT9) == ERR_NOT_REGISTERED);
    CHECK(ajm_finalize(ctx) == 0);
    CHECK(ajm_finalize(ctx) == ERR_INVALID_CONTEXT);
    uint32_t again = 0;
    CHECK(ajm_initialize(0, &again) == 0 && again == ctx);
    CHECK(ajm_finalize(again) == 0);
}

/* ---- decoding ---- */
enum { MULTIPLE = 1 << 12, WITH_INFO = 1 << 11, SEGMENTS = 32, MOST_CHANNELS = 2 };
#define WITH_STREAM (UINT64_C(1) << 47)
#define WITH_FORMAT (UINT64_C(1) << 46)
#define FROM_RIFF (UINT64_C(1) << 32)

/* What the game's own streams decode to, measured with FFmpeg's decoder: the level of each equal part of each channel. */
typedef struct {
    const char *sha256;
    int channels, superframe, segments;
    uint32_t samples;
    uint16_t levels[MOST_CHANNELS][SEGMENTS];
} Reference;
static const Reference references[] = {
    {"09485874fcc6554962b300f57d6b71fcc6b50088a536fab340a8e9405f73b9cc", 1, 224, 32, 33725,
     {{269, 763, 1789, 2570, 2195, 1915, 2134, 2033, 2048, 2118, 1639, 837, 144, 789, 1400, 2732, 2870, 1837, 922, 1278, 2804, 2672, 2545, 2430,
       2687, 2883, 889, 571, 412, 121, 75, 35}}},
    {"0a3ffe07dc7e9d6e5c77da1ec61a721f0cafb9eeeb7dd1470d66bfd5ca662268", 2, 448, 16, 641469,
     {{7495, 6700, 6401, 6612, 6046, 5298, 7082, 6142, 5841, 6224, 5045, 4138, 1549, 658, 234, 50},
      {7259, 6090, 6383, 5929, 6194, 5852, 6349, 6999, 6062, 5908, 5177, 3523, 2141, 941, 320, 77}}},
    {"9025969aa70f9775e3f81431e4330a4e204f257234bf1c41de6630a5f0a8a6f4", 2, 320, 16, 1658222,
     {{1421, 1469, 1431, 1455, 1646, 1589, 1654, 1785, 1775, 1664, 1543, 1480, 1620, 1420, 1480, 1301},
      {1245, 1296, 1107, 1167, 1418, 1375, 1390, 1551, 1539, 1564, 1496, 1467, 1750, 1443, 1416, 1264}}},
};
enum { REFERENCES = sizeof(references) / sizeof(*references) };
static struct { unsigned char *data; size_t size; } streams[REFERENCES];

static int same_levels(const Reference *r, const int16_t *pcm, size_t samples) {
    const size_t part = r->samples / (uint32_t)r->segments;
    if (samples != r->samples) return 0;
    for (int c = 0; c < r->channels; ++c) for (int s = 0; s < r->segments; ++s) {
        double sum = 0;
        for (size_t i = 0; i < part; ++i) {
            const double v = pcm[((size_t)s * part + i) * (size_t)r->channels + (size_t)c];
            sum += v * v;
        }
        const double expected = r->levels[c][s];
        if (fabs(sqrt(sum / (double)part) - expected) > expected * 0.05 + 20) return 0;
    }
    return 1;
}

typedef struct { SidebandResult result; SidebandStream stream; } StreamSideband;
static uint32_t run(uint32_t ctx, uint32_t instance, uint64_t flags, const void *in, size_t in_size, void *out, size_t out_size, void *side,
                    size_t side_size) {
    unsigned char buffer[256];
    unsigned char *end = job_run(buffer, instance, flags, (void *)in, in_size, out, out_size, side, side_size, NULL);
    BatchError error;
    uint32_t batch = 0;
    CHECK(ajm_batch_start(ctx, buffer, (uint32_t)(end - buffer), 0, &error, &batch) == 0);
    CHECK(ajm_batch_wait(ctx, batch, 0, &error) == 0);
    return (uint32_t)((SidebandResult *)side)->result;
}
static uint32_t instance_of(uint32_t ctx, int format) {
    uint32_t instance = 0;
    CHECK(ajm_instance_create(ctx, CODEC_AT9, 1 | ((uint64_t)format << 7) | FROM_RIFF, &instance) == 0);
    return instance;
}

/* Feeds a RIFF stream the way the game does, piece by piece; the samples per channel, or 0 when a job fails. */
static size_t decode(uint32_t ctx, uint32_t instance, const Reference *r, const unsigned char *data, size_t size, size_t piece, void *pcm,
                     int sample_size) {
    const size_t one = (size_t)r->channels * (size_t)sample_size, room = r->samples * one;
    size_t at = 0, written = 0;
    while (at < size) {
        StreamSideband side;
        const size_t given = size - at < piece ? size - at : piece, left = room - written;
        const uint32_t result = run(ctx, instance, MULTIPLE | WITH_STREAM, data + at, given, (unsigned char *)pcm + written,
                                    left < 65536 ? left : 65536, &side, sizeof(side));
        if (result & ~(uint32_t)(RESULT_PARTIAL_INPUT | RESULT_NOT_ENOUGH_ROOM)) return 0;
        if (side.stream.input_consumed <= 0 || side.stream.input_consumed > (int32_t)given || side.stream.output_written < 0) return 0;
        at += (size_t)side.stream.input_consumed;
        written += (size_t)side.stream.output_written;
        if (written > room || side.stream.total_decoded_samples != written / one) return 0;
    }
    return written / one;
}

static void test_format(uint32_t ctx, const Reference *r, const unsigned char *data, size_t size) {
    struct { SidebandResult result; SidebandStream stream; SidebandFormat format; uint32_t frames[2]; At9Info info; } side;
    int16_t pcm[256 * MOST_CHANNELS * 4];
    const uint32_t instance = instance_of(ctx, FORMAT_S16);
    const uint32_t result = run(ctx, instance, WITH_INFO | MULTIPLE | WITH_STREAM | WITH_FORMAT, data, size, pcm, sizeof(pcm), &side, sizeof(side));
    CHECK(!(result & ~(uint32_t)(RESULT_PARTIAL_INPUT | RESULT_NOT_ENOUGH_ROOM)));
    CHECK(side.format.channels == (uint32_t)r->channels && side.format.channel_mask == (r->channels == 1 ? 4u : 3u));
    CHECK(side.format.sample_rate == 48000 && side.format.encoding == FORMAT_S16);
    CHECK(side.format.bitrate == (uint32_t)(48000 * r->superframe * 8 / 1024));
    CHECK(side.info.super_frame_size == (uint32_t)r->superframe && side.info.frames_in_super_frame == 4 && side.info.frame_samples == 256);
    CHECK(side.frames[0] >= 4 && side.stream.output_written <= (int32_t)sizeof(pcm));
    CHECK(ajm_instance_destroy(ctx, instance) == 0);
}

static void test_real_stream(uint32_t ctx, const Reference *r, const unsigned char *data, size_t size) {
    const size_t count = r->samples * (size_t)r->channels;
    int16_t *s16 = calloc(count, 2), *again = calloc(count, 2);
    int32_t *s32 = calloc(count, 4);
    float *real = calloc(count, 4);
    if (!s16 || !again || !s32 || !real) exit(1);
    test_format(ctx, r, data, size);
    const size_t before = frames_decoded;
    uint32_t instance = instance_of(ctx, FORMAT_S16);
    CHECK(decode(ctx, instance, r, data, size, 8192, s16, 2) == r->samples);
    CHECK(frames_decoded - before >= r->samples / 256);
    CHECK(same_levels(r, s16, r->samples));
    CHECK(decode(ctx, instance, r, data, size, (size_t)r->superframe + 200, again, 2) == r->samples);
    CHECK(!memcmp(s16, again, count * 2));
    CHECK(ajm_instance_destroy(ctx, instance) == 0);

    instance = instance_of(ctx, FORMAT_FLOAT);
    CHECK(decode(ctx, instance, r, data, size, 8192, real, 4) == r->samples);
    CHECK(ajm_instance_destroy(ctx, instance) == 0);
    instance = instance_of(ctx, FORMAT_S32);
    CHECK(decode(ctx, instance, r, data, size, 8192, s32, 4) == r->samples);
    CHECK(ajm_instance_destroy(ctx, instance) == 0);
    size_t different = 0;
    for (size_t i = 0; i < count; ++i) different += real[i] != (float)s16[i] / 32768.0f || s32[i] != (int32_t)s16[i] * 65536;
    CHECK(different == 0);

    /* The levels tell a wrong decoding from the right one. */
    if (r->channels == 2) {
        for (size_t i = 0; i < count; i += 2) { again[i] = s16[i + 1]; again[i + 1] = s16[i]; }
    } else {
        memset(again, 0, count * 2);
        memcpy(again + 512, s16, (count - 512) * 2);
    }
    CHECK(!same_levels(r, again, r->samples));
    memset(again, 0, count * 2);
    CHECK(!same_levels(r, again, r->samples) && !same_levels(r, s16, r->samples - 1));
    free(s16); free(again); free(s32); free(real);
}

static void test_invalid_data(uint32_t ctx, const Reference *r, const unsigned char *stream, size_t size) {
    const size_t header = size - size / (size_t)r->superframe * (size_t)r->superframe, frame = (size_t)r->superframe;
    unsigned char *bad = malloc(size);
    int16_t pcm[256 * MOST_CHANNELS * 4], untouched[256 * MOST_CHANNELS * 4], good[256 * MOST_CHANNELS * 4];
    if (!bad) exit(1);
    memset(untouched, 0x55, sizeof(untouched));
    StreamSideband side;
    uint32_t instance = instance_of(ctx, FORMAT_S16);

    memset(pcm, 0x55, sizeof(pcm));
    CHECK(run(ctx, instance, MULTIPLE | WITH_STREAM, stream + header, frame, pcm, sizeof(pcm), &side, sizeof(side)) & RESULT_NOT_INITIALIZED);
    CHECK(side.stream.input_consumed == 0 && side.stream.output_written == 0);
    CHECK(run(ctx, instance, MULTIPLE | WITH_STREAM, stream, header + frame - 1, pcm, sizeof(pcm), &side, sizeof(side)) == RESULT_PARTIAL_INPUT);
    CHECK(side.stream.input_consumed == (int32_t)header && side.stream.output_written == 0);
    CHECK(!memcmp(pcm, untouched, sizeof(pcm)));

    memcpy(bad, stream, size);
    bad[header] = 0x40; /* a first frame that asks for the parameters of the one before it */
    CHECK(run(ctx, instance, MULTIPLE | WITH_STREAM, bad, header + frame, pcm, sizeof(pcm), &side, sizeof(side)) == (RESULT_CODEC_ERROR | RESULT_FATAL));
    CHECK(side.result.internal_result != 0 && side.stream.input_consumed == (int32_t)header && side.stream.output_written == 0);
    CHECK(!memcmp(pcm, untouched, sizeof(pcm)));

    CHECK(!(run(ctx, instance, MULTIPLE | WITH_STREAM, stream, header + frame, good, sizeof(good), &side, sizeof(side)) & (RESULT_CODEC_ERROR | RESULT_FATAL)));
    CHECK(side.stream.output_written == (int32_t)((1024 - 256) * r->channels * 2)); /* the stream's own delay is left out */
    CHECK(ajm_instance_destroy(ctx, instance) == 0);

    instance = instance_of(ctx, FORMAT_S16);
    memcpy(bad, stream, size);
    for (size_t i = 12; i + 8 < header; ++i) if (!memcmp(bad + i, "fmt ", 4)) { bad[i + 8 + 44] = 0; break; }
    CHECK(run(ctx, instance, MULTIPLE | WITH_STREAM, bad, header + frame, pcm, sizeof(pcm), &side, sizeof(side)) & RESULT_NOT_INITIALIZED);
    CHECK(side.stream.output_written == 0 && !memcmp(pcm, untouched, sizeof(pcm)));
    CHECK(ajm_instance_destroy(ctx, instance) == 0);
    free(bad);
}

static int builds_seen, builds_missing;
static char build_seen[32];
static unsigned streams_seen;
static void end_of_build(void) {
    if (!build_seen[0]) return;
    ++builds_seen;
    CHECK(streams_seen == (1u << REFERENCES) - 1);
    if (streams_seen == (1u << REFERENCES) - 1) printf("coverage: ATRAC9 decoding | %s\n", build_seen);
    streams_seen = 0; build_seen[0] = 0;
}
static void keep_sample(const Atrac9Sample *sample) {
    if (strcmp(build_seen, sample->build)) {
        end_of_build();
        snprintf(build_seen, sizeof(build_seen), "%s", sample->build);
    }
    for (int i = 0; i < REFERENCES; ++i) {
        if (strcmp(references[i].sha256, sample->sha256)) continue;
        streams_seen |= 1u << i;
        if (streams[i].data) return;
        streams[i].data = malloc(sample->size);
        if (!streams[i].data) exit(1);
        memcpy(streams[i].data, sample->data, sample->size);
        streams[i].size = sample->size;
        return;
    }
    printf("note: %s: %s begins with another stream\n", sample->build, sample->file);
}
static void missing_build(const char *build) {
    ++builds_missing;
    printf("not covered: the game's own ATRAC9 streams of %s (TSR_TEST_PACKAGES, game/prepared)\n", build);
}

static void test_real_decoding(void) {
    uint32_t ctx = 0;
    atrac9_samples(keep_sample, missing_build);
    end_of_build();
    CHECK(builds_seen + builds_missing == 9);
    CHECK(ajm_initialize(0, &ctx) == 0 && ajm_module_register(ctx, CODEC_AT9, 0) == 0);
    for (int i = 0; i < REFERENCES; ++i) {
        if (!streams[i].data) continue;
        test_real_stream(ctx, &references[i], streams[i].data, streams[i].size);
        test_invalid_data(ctx, &references[i], streams[i].data, streams[i].size);
        free(streams[i].data);
    }
    CHECK(ajm_finalize(ctx) == 0);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(runtime_ajm_resolve("sceAjmBatchStartBuffer") == (uintptr_t)ajm_batch_start);
    CHECK(runtime_ajm_resolve("sceAjmBatchWait") == (uintptr_t)ajm_batch_wait);
    uint32_t ctx = 0, instance[2] = {0, 0};
    test_context_and_instances(&ctx, instance);
    test_batch_lifecycle(ctx, instance[0]);
    test_slot_exhaustion(ctx, instance[0]);
    test_malformed_batches(ctx, instance[0]);
    test_destroyed_instance(ctx, instance[0]);
    test_finalize(ctx);
    test_real_decoding();
    runtime_ajm_report();
    printf("ajm: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
