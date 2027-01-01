// The game's video decoder (libSceVideodec2) as the program has it, on made-up H.264 videos whose pixels are known exactly.
#include "h264_stream.h"

#include "announced.h"

#include "core/libraries/libs.h"
#include "core/libraries/videodec/videodec2.h"
#include "core/libraries/videodec/videodec_error.h"

#include <array>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using namespace fixture;
using namespace Libraries::Videodec2;

namespace {

std::map<std::string, uint64_t> registered;

} // namespace

// In place of the one that gives the functions to the loader.
void Core::Loader::SymbolsResolver::AddSymbol(const char* nid, const char* library, const char*, SymbolType, u64 address) {
    CHECK(std::string(library) == "libSceVideodec2" && address && registered.emplace(nid, address).second);
}

namespace {

constexpr uint8_t kUntouched = 0xA5;
constexpr size_t kInfoSize = sizeof(OrbisVideodec2AvcPictureInfo);

size_t Up(size_t value, size_t unit) { return (value + unit - 1) / unit * unit; }
size_t PictureBytes(int width, int height) { return Up(size_t(width), 64) * Up(size_t(height), 16) * 3 / 2; }

OrbisVideodec2DecoderConfigInfo Config(int width = 0, int height = 0) {
    OrbisVideodec2DecoderConfigInfo config{};
    config.this_size = sizeof(config);
    config.codec_type = OrbisVideodec2CodecType::Avc;
    config.max_frame_width = width;
    config.max_frame_height = height;
    return config;
}

OrbisVideodec2DecoderMemoryInfo Memory() {
    OrbisVideodec2DecoderMemoryInfo memory{};
    memory.this_size = sizeof(memory);
    return memory;
}

struct Shown {
    s32 code = ORBIS_OK;
    bool valid = false, accepted = false;
    std::vector<uint8_t> bytes; // the frame buffer, the picture's information included
    OrbisVideodec2OutputInfo output{};
    OrbisVideodec2AvcPictureInfo info{};
};

class Player {
public:
    explicit Player(size_t capacity) : capacity_(capacity) {
        const auto config = Config();
        const auto memory = Memory();
        REQUIRE(sceVideodec2CreateDecoder(&config, &memory, &decoder_) == ORBIS_OK && decoder_);
    }
    ~Player() { CHECK(sceVideodec2DeleteDecoder(decoder_) == ORBIS_OK); }
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    Shown Decode(std::vector<uint8_t> unit, uint64_t time = 0, uint64_t attached = 0) {
        OrbisVideodec2InputData input{};
        input.this_size = sizeof(input);
        input.au_data = unit.data();
        input.au_size = unit.size();
        input.pts_data = time;
        input.dts_data = time;
        input.attached_data = attached;
        return Take([&](auto* buffer, auto* output) { return sceVideodec2Decode(decoder_, &input, buffer, output); });
    }
    Shown Flush() {
        return Take([&](auto* buffer, auto* output) { return sceVideodec2Flush(decoder_, buffer, output); });
    }
    s32 Reset() { return sceVideodec2Reset(decoder_); }

    // Every picture of the video, whichever call it comes out of.
    std::vector<Shown> Play(const std::vector<std::vector<uint8_t>>& units) {
        std::vector<Shown> pictures;
        const auto keep = [&](Shown shown) {
            CHECK(shown.code == ORBIS_OK);
            const bool valid = shown.valid;
            if (valid) pictures.push_back(std::move(shown));
            return valid;
        };
        for (size_t i = 0; i < units.size(); ++i) keep(Decode(units[i], 1000 + i * 3003, 0xAB00 + i));
        for (size_t left = units.size() + 2; left && keep(Flush()); --left) {}
        return pictures;
    }

private:
    template <class Call> Shown Take(Call call) {
        Shown shown;
        shown.bytes.assign(capacity_ + 64, kUntouched);
        OrbisVideodec2FrameBuffer buffer{sizeof(OrbisVideodec2FrameBuffer), shown.bytes.data(), capacity_, false};
        shown.output.this_size = sizeof(shown.output);
        shown.code = call(&buffer, &shown.output);
        shown.valid = shown.output.is_valid;
        shown.accepted = buffer.is_accepted;
        static std::mutex counting; // of the checks, for several players at once
        const std::scoped_lock lock(counting);
        CHECK(std::all_of(shown.bytes.end() - 64, shown.bytes.end(), [](uint8_t byte) { return byte == kUntouched; }));
        if (shown.valid) {
            shown.info.this_size = sizeof(shown.info);
            CHECK(sceVideodec2GetAvcPictureInfo(&shown.output, &shown.info, nullptr) == ORBIS_OK);
        }
        return shown;
    }

    size_t capacity_;
    OrbisVideodec2Decoder decoder_ = nullptr;
};

// What of the picture the frame buffer does not hold: its samples in NV12, 64 to a row, and the last row repeated below.
std::string Difference(const h264::Picture& wanted, const std::vector<uint8_t>& bytes) {
    const size_t pitch = Up(size_t(wanted.width), 64), rows = Up(size_t(wanted.height), 16);
    if (bytes.size() < pitch * rows * 3 / 2) return "it is too small";
    for (size_t y = 0; y < rows; ++y) {
        const size_t from = std::min(y, size_t(wanted.height) - 1);
        for (size_t x = 0; x < size_t(wanted.width); ++x) {
            if (bytes[y * pitch + x] != wanted.luma[from * wanted.width + x]) return std::format("brightness at {},{}", x, y);
        }
    }
    const size_t width = size_t(wanted.ChromaWidth());
    for (size_t y = 0; y < rows / 2; ++y) {
        const size_t from = std::min(y, size_t(wanted.ChromaHeight()) - 1);
        for (size_t x = 0; x < width; ++x) {
            const uint8_t* const pair = &bytes[(rows + y) * pitch + x * 2];
            if (pair[0] != wanted.cb[from * width + x] || pair[1] != wanted.cr[from * width + x]) return std::format("colour at {},{}", x, y);
        }
    }
    return {};
}

void CheckPicture(const h264::Picture& wanted, const Shown& shown) {
    const std::string difference = Difference(wanted, shown.bytes);
    const About which(difference.empty() ? "the picture" : "wrong " + difference);
    CHECK(difference.empty());
    CHECK(shown.accepted && shown.output.picture_count == 1 && !shown.output.is_error_frame);
    CHECK(shown.output.codec_type == OrbisVideodec2CodecType::Avc);
    CHECK(shown.output.frame_width == Up(size_t(wanted.width), 16) && shown.output.frame_height == Up(size_t(wanted.height), 16));
    CHECK(shown.output.frame_pitch == Up(size_t(wanted.width), 64) && shown.output.frame_pitch_in_bytes == shown.output.frame_pitch);
    CHECK(shown.output.frame_buffer_size == PictureBytes(wanted.width, wanted.height));
}

size_t Room(int width, int height) { return PictureBytes(width, height) + kInfoSize; }

void Creating() {
    auto config = Config();
    auto memory = Memory();
    OrbisVideodec2Decoder decoder = nullptr;
    CHECK(sceVideodec2CreateDecoder(nullptr, &memory, &decoder) == ORBIS_VIDEODEC2_ERROR_ARGUMENT_POINTER);
    CHECK(sceVideodec2CreateDecoder(&config, &memory, nullptr) == ORBIS_VIDEODEC2_ERROR_ARGUMENT_POINTER);
    config.this_size = 8;
    CHECK(sceVideodec2CreateDecoder(&config, &memory, &decoder) == ORBIS_VIDEODEC2_ERROR_STRUCT_SIZE);
    config = Config();
    config.codec_type = OrbisVideodec2CodecType(2);
    CHECK(sceVideodec2CreateDecoder(&config, &memory, &decoder) == ORBIS_VIDEODEC2_ERROR_CODEC_TYPE && !decoder);
    for (const auto type : {OrbisVideodec2CodecType::Avc, OrbisVideodec2CodecType::Hevc}) {
        config.codec_type = type;
        REQUIRE(sceVideodec2CreateDecoder(&config, &memory, &decoder) == ORBIS_OK && decoder);
        CHECK(sceVideodec2DeleteDecoder(decoder) == ORBIS_OK);
        decoder = nullptr;
    }
    CHECK(sceVideodec2DeleteDecoder(nullptr) == ORBIS_VIDEODEC2_ERROR_DECODER_INSTANCE);
    CHECK(sceVideodec2Reset(nullptr) == ORBIS_VIDEODEC2_ERROR_DECODER_INSTANCE);

    OrbisVideodec2ComputeMemoryInfo compute{sizeof(OrbisVideodec2ComputeMemoryInfo), 0, nullptr};
    CHECK(sceVideodec2QueryComputeMemoryInfo(&compute) == ORBIS_OK && compute.cpu_gpu_memory_size);
    OrbisVideodec2ComputeConfigInfo queue_config{};
    queue_config.this_size = sizeof(queue_config);
    OrbisVideodec2ComputeQueue queue = nullptr;
    CHECK(sceVideodec2AllocateComputeQueue(&queue_config, &compute, &queue) == ORBIS_VIDEODEC2_ERROR_MEMORY_POINTER);
    compute.cpu_gpu_memory = &compute;
    CHECK(sceVideodec2AllocateComputeQueue(&queue_config, &compute, &queue) == ORBIS_OK && queue == &compute);
    queue_config.compute_queue_id = 8;
    CHECK(sceVideodec2AllocateComputeQueue(&queue_config, &compute, &queue) == ORBIS_VIDEODEC2_ERROR_COMPUTE_QUEUE_ID);
}

void OnePicture() {
    const h264::Picture picture = h264::Pattern(64, 32, 1);
    Player player(Room(64, 32));
    const std::vector<Shown> shown = player.Play({h264::Encoder(64, 32).Key(picture)});
    REQUIRE(shown.size() == 1);
    CheckPicture(picture, shown[0]);
    const auto& info = shown[0].info;
    CHECK(info.is_valid && info.pts_data == 1000 && info.dts_data == 1000 && info.attached_data == 0xAB00 && info.idr_pictureflag == 1);
    CHECK(info.pic_width_in_mbs_minus1 == 3 && info.pic_height_in_map_units_minus1 == 1 && info.frame_mbs_only_flag == 1);
    CHECK(!info.frame_cropping_flag && !info.frame_crop_right_offset && !info.frame_crop_bottom_offset);
}

void ManyPictures() {
    h264::Encoder encoder(80, 48);
    std::vector<std::vector<uint8_t>> units;
    std::vector<h264::Picture> wanted;
    for (int i = 0; i < 24; ++i) {
        const bool same = i % 4 != 0;
        if (!same) wanted.push_back(h264::Pattern(80, 48, i));
        else wanted.push_back(wanted.back());
        units.push_back(same ? encoder.Same() : encoder.Key(wanted.back()));
    }
    Player player(Room(80, 48));
    const std::vector<Shown> shown = player.Play(units);
    REQUIRE(shown.size() == wanted.size());
    for (size_t i = 0; i < shown.size(); ++i) {
        const About which(std::format("picture {}", i));
        CheckPicture(wanted[i], shown[i]);
        CHECK(shown[i].info.pts_data == 1000 + i * 3003 && shown[i].info.attached_data == 0xAB00 + i);
        CHECK(shown[i].info.idr_pictureflag == (i % 4 == 0));
    }
}

void CutPictures() {
    for (const auto [width, height] : {std::pair{44, 30}, {66, 18}, {128, 34}, {18, 2}}) {
        const About which(std::format("{}x{}", width, height));
        const h264::Picture picture = h264::Pattern(width, height, 5);
        Player player(Room(width, height));
        const std::vector<Shown> shown = player.Play({h264::Encoder(width, height).Key(picture)});
        REQUIRE(shown.size() == 1);
        CheckPicture(picture, shown[0]);
        CHECK(shown[0].info.frame_cropping_flag);
        CHECK(shown[0].info.frame_crop_right_offset == Up(size_t(width), 64) - width && shown[0].info.frame_crop_bottom_offset == Up(size_t(height), 16) - height);
    }
}

// The size of the game's videos, into the buffer the library itself asks for.
void FullHd() {
    const h264::Picture picture = h264::Pattern(1920, 1080, 9);
    h264::Encoder encoder(1920, 1080);
    for (const auto [width, height] : {std::pair{0, 0}, {1920, 1080}}) {
        const auto config = Config(width, height);
        auto memory = Memory();
        CHECK(sceVideodec2QueryDecoderMemoryInfo(&config, &memory) == ORBIS_OK);
        CHECK(memory.cpu_memory_size && memory.gpu_memory_size && memory.cpu_gpu_memory_size && memory.frame_buffer_alignment == 0x100);
        Player player(memory.max_frame_buffer_size);
        const std::vector<Shown> shown = player.Play({encoder.Key(picture), encoder.Same()});
        REQUIRE(shown.size() == 2);
        for (const Shown& one : shown) CheckPicture(picture, one);
    }
    auto config = Config();
    auto memory = Memory();
    config.max_level = 150;
    CHECK(sceVideodec2QueryDecoderMemoryInfo(&config, &memory) == ORBIS_OK && memory.max_frame_buffer_size >= Room(3840, 2160));
    memory.this_size = 1;
    CHECK(sceVideodec2QueryDecoderMemoryInfo(&config, &memory) == ORBIS_VIDEODEC2_ERROR_STRUCT_SIZE);
}

void SmallBuffer() {
    const h264::Picture picture = h264::Pattern(64, 32, 2);
    for (const size_t room : {size_t{0}, kInfoSize - 1, kInfoSize, Room(64, 32) - 1}) {
        const About which(std::format("{} bytes", room));
        Player player(room);
        Shown shown = player.Decode(h264::Encoder(64, 32).Key(picture));
        if (shown.code == ORBIS_OK && !shown.valid) shown = player.Flush();
        CHECK(shown.code == ORBIS_VIDEODEC2_ERROR_FRAME_BUFFER_SIZE && !shown.valid && !shown.accepted);
        CHECK(std::ranges::all_of(shown.bytes, [](uint8_t byte) { return byte == kUntouched; }));
    }
}

void DamagedVideo() {
    const h264::Picture first = h264::Pattern(64, 48, 3), last = h264::Pattern(64, 48, 4);
    h264::Encoder encoder(64, 48);
    const std::vector<uint8_t> good = encoder.Key(first);
    Player player(Room(64, 48));
    std::vector<std::vector<uint8_t>> broken = {{1}, std::vector<uint8_t>(500, 0), std::vector<uint8_t>(500, 0xFF)};
    for (const size_t size : {size_t{5}, size_t{12}, size_t{40}, good.size() / 2, good.size() - 1}) broken.emplace_back(good.begin(), good.begin() + size);
    for (size_t at = 4; at < good.size(); at += 97) {
        broken.push_back(good);
        broken.back()[at] ^= 0x5A;
    }
    for (const auto& unit : broken) {
        const Shown shown = player.Decode(unit);
        CHECK(shown.code == ORBIS_OK || shown.code == ORBIS_VIDEODEC2_ERROR_API_FAIL || shown.code == ORBIS_VIDEODEC2_ERROR_FRAME_BUFFER_SIZE);
        CHECK(shown.valid == shown.accepted);
    }
    CHECK(player.Decode({}).code != ORBIS_OK);
    CHECK(player.Reset() == ORBIS_OK);
    const std::vector<Shown> shown = player.Play({encoder.Key(last)});
    REQUIRE(shown.size() == 1);
    CheckPicture(last, shown[0]);
}

void Restarting() {
    const h264::Picture before = h264::Pattern(64, 32, 6), after = h264::Pattern(48, 64, 7);
    Player player(Room(64, 64));
    CHECK(!player.Flush().valid);
    for (int round = 0; round < 3; ++round) {
        const About which(std::format("round {}", round));
        h264::Encoder small(64, 32), tall(48, 64);
        CHECK(player.Play({small.Key(before), small.Same()}).size() == 2);
        CHECK(!player.Flush().valid);
        CHECK(player.Reset() == ORBIS_OK);
        const std::vector<Shown> shown = player.Play({tall.Key(after)});
        REQUIRE(shown.size() == 1);
        CheckPicture(after, shown[0]);
        CHECK(player.Reset() == ORBIS_OK);
    }
}

void PictureInformation() {
    Player player(Room(64, 32));
    const std::vector<Shown> shown = player.Play({h264::Encoder(64, 32).Key(h264::Pattern(64, 32, 8))});
    REQUIRE(shown.size() == 1);
    OrbisVideodec2OutputInfo output = shown[0].output;
    std::vector<uint8_t> bytes = shown[0].bytes;
    output.frame_buffer = bytes.data();
    std::array<uint8_t, 64> room;
    room.fill(kUntouched);
    const uint64_t asked = 24;
    std::memcpy(room.data(), &asked, sizeof(asked));
    CHECK(sceVideodec2GetPictureInfo(&output, room.data(), nullptr) == ORBIS_OK);
    CHECK(room[8] == 1 && std::all_of(room.begin() + asked, room.end(), [](uint8_t byte) { return byte == kUntouched; }));
    CHECK(sceVideodec2GetPictureInfo(nullptr, room.data(), nullptr) == ORBIS_VIDEODEC2_ERROR_ARGUMENT_POINTER);
    output.this_size = 5;
    CHECK(sceVideodec2GetPictureInfo(&output, room.data(), nullptr) == ORBIS_VIDEODEC2_ERROR_STRUCT_SIZE);
    output.this_size = sizeof(output) - 8;
    output.picture_count = 0;
    CHECK(sceVideodec2GetPictureInfo(&output, room.data(), nullptr) == ORBIS_OK);
}

void SeveralAtOnce() {
    std::array<std::string, 4> wrong;
    std::vector<std::thread> threads;
    std::vector<std::unique_ptr<Player>> players;
    for (size_t i = 0; i < wrong.size(); ++i) players.push_back(std::make_unique<Player>(Room(96, 64)));
    for (size_t i = 0; i < wrong.size(); ++i) {
        threads.emplace_back([&, i] {
            h264::Encoder encoder(96, 64);
            for (int turn = 0; turn < 20 && wrong[i].empty(); ++turn) {
                const h264::Picture picture = h264::Pattern(96, 64, int(i) * 100 + turn);
                Shown shown = players[i]->Decode(encoder.Key(picture));
                if (!shown.valid) shown = players[i]->Flush();
                wrong[i] = shown.valid ? Difference(picture, shown.bytes) : "no picture";
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (const std::string& one : wrong) CHECK(one.empty());
}

void Registered() {
    registered.clear();
    Core::Loader::SymbolsResolver resolver;
    RegisterLib(&resolver);
    CHECK(registered.size() == 12);
    for (const char* const nid : {"852F5+q6+iM", "CNNRoRYd8XI", "RnDibcGCPKw", "UvtA3FAiF4Y", "eD+X2SmxUt4", "jwImxXRGSKA", "l1hXwscLuCY", "qqMCwlULR+E", "wJXikG6QFN8"}) {
        const About which(nid);
        CHECK(registered.contains(nid));
    }
    CHECK(registered["852F5+q6+iM"] == uint64_t(&sceVideodec2Decode));
}

void Counterproofs() {
    const h264::Picture picture = h264::Pattern(44, 30, 10);
    Player player(Room(44, 30));
    const std::vector<Shown> shown = player.Play({h264::Encoder(44, 30).Key(picture)});
    REQUIRE(shown.size() == 1);
    const std::vector<uint8_t>& good = shown[0].bytes;
    REQUIRE(Difference(picture, good).empty());
    const auto changed = [&](auto change) {
        std::vector<uint8_t> bytes = good;
        change(bytes);
        return Difference(picture, bytes);
    };
    constexpr size_t pitch = 64, rows = 32;
    CHECK(changed([](auto& bytes) { std::rotate(bytes.begin(), bytes.begin() + 1, bytes.end()); }).starts_with("brightness"));
    CHECK(changed([](auto& bytes) { bytes[31 * pitch + 3] ^= 1; }) == "brightness at 3,31");
    CHECK(changed([](auto& bytes) { for (size_t x = 0; x < 44; x += 2) std::swap(bytes[rows * pitch + x], bytes[rows * pitch + x + 1]); }).starts_with("colour"));
    CHECK(changed([](auto& bytes) { bytes[(rows + 15) * pitch + 43] ^= 1; }) == "colour at 21,15");
    CHECK(!Difference(h264::Pattern(44, 30, 11), good).empty());
    CHECK(Difference(picture, {}) == "it is too small");
}

constexpr Scenario kScenarios[] = {
    {1301, "decoders created, refused and deleted, and the compute queue", Creating},
    {1302, "one picture, sample by sample, with its information", OnePicture},
    {1303, "pictures in order, each with its time, and pictures that repeat the last one", ManyPictures},
    {1304, "sizes that are no whole blocks: the cut, the row length and the rows below", CutPictures},
    {1305, "1920x1080 into the buffer the library asks for", FullHd},
    {1306, "a buffer too small is refused and stays as it was", SmallBuffer},
    {1307, "damaged and cut videos, and a good one after them", DamagedVideo},
    {1308, "the end of a video, a restart and a video of another size", Restarting},
    {1309, "the picture's information in the size asked for", PictureInformation},
    {1310, "four videos at once", SeveralAtOnce},
    {1311, "the functions the game asks for", Registered},
    {1312, "counterproofs: a shifted, swapped, missing or different sample is noticed", Counterproofs},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("video decoder", argc, argv);
}
