// Report 13S-V7K86M, the scenarios that draw: what the game's streams, textures and targets deliver to the simulated
// driver around an impossible descriptor, saves and stored pipelines beside it, and the counterproofs.
// Part of bugreports02_tests.cpp.
#pragma once

#ifndef TSR_BR02_DEFECT
#define TSR_BR02_DEFECT 0
#endif
constexpr bool kDefective = TSR_BR02_DEFECT; // the program that carries the defects

#define IS(condition, what) fixture::Check(static_cast<bool>(condition), __LINE__, what)

// ------------------------------------------------------------------ draws ---

bool ReadsZero(const RecordedDraw& draw, u32 location) {
    const auto stream = std::ranges::find(draw.streams, location, &BoundStream::location);
    return stream != draw.streams.end() && std::ranges::all_of(stream->elements, [](const auto& bytes) {
        return std::ranges::all_of(bytes, [](u8 byte) { return byte == 0; });
    });
}
// OpenGL: a disabled attribute has the context's constant value.
bool ReadsZero(const GlDraw& draw, u32 location) { return !draw.attributes.contains(location); }

template <typename Recorded> bool DeliversInput(const Recorded& draw, const Scene& scene, u32 input) {
    switch (input) {
    case 0: return Delivers(draw, 0, scene.positions, scene.count);
    case 1: return Delivers(draw, 1, scene.uvs, scene.count);
    case 2: return Delivers(draw, 2, scene.colors, scene.count);
    default: return Delivers(draw, 3, scene.normals, scene.count);
    }
}
// Every stream has the guest's own bytes, but for `broken`, which reads as zeros.
template <typename Recorded> void CheckStreams(const std::vector<Recorded>& draws, const Scene& scene, int broken = -1) {
    IS(draws.size() == 1, "the draw reaches the driver");
    REQUIRE(draws.size() == 1);
    for (int i = 0; i < int(Scene::kInputs); ++i) {
        if (i != broken) {
            IS(DeliversInput(draws[0], scene, u32(i)), broken < 0 ? "every stream has the guest's bytes" : "the other streams keep their bytes");
        } else {
            IS(ReadsZero(draws[0], u32(i)), "the rejected stream reads as zeros");
        }
    }
}
AmdGpu::Buffer Broken(AmdGpu::Buffer sharp) {
    sharp.data_format = 15;
    sharp.num_format = 7;
    return sharp;
}
void NoMisuse() {
    std::scoped_lock lock{driver.mutex};
    for (const auto& what : driver.misuse) {
        IS(false, "the driver was misused: " + what);
    }
    for (const auto& what : gl_driver.misuse) {
        IS(false, "OpenGL was misused: " + what);
    }
    IS(driver.misuse.empty() && gl_driver.misuse.empty(), "the driver is used correctly");
}
// Valid, then impossible, then valid again, in one stream of a draw.
template <typename Game> void Interrupted(Game& game, u32 stream = 1, u64 id = 1) {
    Scene scene(id);
    const auto valid = scene.table[stream];
    CheckStreams(game.Draw(scene), scene);
    scene.table[stream] = Broken(valid);
    CheckStreams(game.Draw(scene), scene, int(stream));
    scene.table[stream] = valid;
    CheckStreams(game.Draw(scene), scene);
}
template <typename Game> void InterruptedOn(Game&& game) {
    GuestMemory::Clear();
    Interrupted(game);
    CHECK(Checks::Rejections(Kind::VertexBuffer) > 0);
    CHECK_IS(Checks::Recoveries(), 1);
    NoMisuse();
}

// ----------------------------------------------------- textures and targets ---

constexpr u32 kTexture = 64;
AmdGpu::Image Texture(const void* texels, u32 width = kTexture, u32 height = kTexture, u32 data_format = 10, u32 num_format = 0) {
    AmdGpu::Image image = AmdGpu::Image::Null(false);
    image.base_address = GuestMemory::Address(texels) >> 8;
    image.data_format = data_format;
    image.num_format = num_format;
    image.width = width - 1;
    image.height = height - 1;
    image.pitch = ((width + 63) & ~63u) - 1;
    image.tiling_index = u64(AmdGpu::TileMode::DisplayLinearAligned);
    return image;
}
Scene TexturedScene(u64 id = 1) {
    Scene scene(id, std::vector<FetchInput>(Scene::kInputs), true);
    scene.image = Texture(GuestMemory::Take<u32>(kTexture * kTexture));
    scene.sampler.raw1 = u64{1} << 20 | u64{1} << 22; // linear
    return scene;
}
// The sampled image and the sampler of a draw; no image is the null descriptor.
bool Samples(const RecordedDraw& draw) { return !draw.image_views.empty() && draw.image_views[0] != 0; }
const VkSamplerCreateInfo& SamplerOf(const RecordedDraw& draw) {
    REQUIRE(!draw.samplers.empty());
    return draw.samplers[0];
}

// ------------------------------------------------------------------ saves ---

// The save data of a made-up player, through the runtime's own layers, in a temporary folder.
class Saves {
public:
    explicit Saves(const char* title = "CUSA10602") : title_(title) {
        fs::create_directories(folder_.path() / "app0");
        fs::create_directories(folder_.path() / "user");
        saves_start(Path("app0").c_str(), Path("user").c_str(), title);
    }
    ~Saves() { Unmount(); }
    bool Mount(const char* name, bool create = false) {
        char point[32] = {};
        const bool mounted = saves_mount(name, create, point, sizeof(point)) == 0;
        if (mounted) {
            points_.push_back(point);
        }
        return mounted;
    }
    void Unmount() {
        for (const auto& point : points_) {
            saves_unmount(point.c_str());
        }
        points_.clear();
    }
    bool Write(const std::string& file, std::span<const u8> data) {
        return saves_write((points_.back() + "/" + file).c_str(), data.data(), data.size()) == s64(data.size());
    }
    s64 Read(const std::string& file, void* to, u64 size) { return saves_read((points_.back() + "/" + file).c_str(), to, size); }
    bool Store(const char* name, std::span<const u8> data) {
        const bool stored = Mount(name, true) && Write("GAME.DAT", data);
        Unmount();
        return stored;
    }
    fs::path HostFile(const char* name) const { return folder_.path() / "user" / "savedata" / "1" / title_ / name / "GAME.DAT"; }
    // Every file under the player's folder and what is in it.
    std::map<std::string, std::string> Files() const {
        std::map<std::string, std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(folder_.path())) {
            if (entry.is_regular_file()) {
                std::ifstream file(entry.path(), std::ios::binary);
                files[entry.path().lexically_relative(folder_.path()).generic_string()].assign(std::istreambuf_iterator<char>(file), {});
            }
        }
        return files;
    }

private:
    std::string Path(const char* name) const { return (folder_.path() / name).generic_string(); }
    fixture::TempFolder folder_;
    std::string title_;
    std::vector<std::string> points_;
};
std::vector<u8> SaveData(size_t size, u8 seed) {
    std::vector<u8> data(size);
    for (size_t i = 0; i < size; ++i) {
        data[i] = u8(i * 7 + seed);
    }
    return data;
}
constexpr size_t kTableBytes = Scene::kInputs * sizeof(AmdGpu::Buffer);

// The memory of the title's descriptor table held the loaded save a moment before. A frame drawn in between must neither
// end the game nor change what the title's first complete frame shows.
void LoadOverTable(VulkanGame& game, Scene& title, const std::function<void(void*)>& load) {
    std::array<AmdGpu::Buffer, Scene::kInputs> own;
    std::memcpy(own.data(), title.table, kTableBytes);
    load(title.table);
    CHECK_IS(game.Draw(title).size(), 1);
    std::memcpy(title.table, own.data(), kTableBytes);
    CheckStreams(game.Draw(title), title);
    NoMisuse();
}

// ------------------------------------------------- stored pipelines and sessions ---

// Every pipeline of the store is loaded, or the wait gives up.
Vulkan::WarmUpCounts WaitWarmUp(VulkanGame& game) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    Vulkan::WarmUpCounts counts{};
    while (!counts.finished && std::chrono::steady_clock::now() < deadline) {
        game.liverpool->SendCommand<true>([&] {
            Probe::Pump(game.Pipelines());
            counts = Probe::Counts(game.Pipelines());
        });
        std::this_thread::yield();
    }
    IS(counts.finished, "the stored pipelines are read");
    return counts;
}
size_t PipelinesMade() {
    std::scoped_lock lock{driver.mutex};
    return driver.pipelines.size();
}
std::map<std::string, std::string> StoredFiles(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        std::ifstream file(entry.path(), std::ios::binary);
        if (entry.is_regular_file()) {
            files[entry.path().filename().string()].assign(std::istreambuf_iterator<char>(file), {});
        }
    }
    return files;
}
size_t StoredKeys(const fs::path& folder) {
    return size_t(std::ranges::count_if(StoredFiles(folder), [](const auto& file) { return file.first.ends_with(".key"); }));
}
void ReadStoredBack(VulkanGame& game, u32 expected) {
    const auto counts = WaitWarmUp(game);
    CHECK_IS(counts.loaded, expected);
    CHECK_IS(counts.rejected, 0);
}

#include "bugreports02_children.h"

// -------------------------------------------------------------- scenarios ---

// Early preparation.
void ScannerWithoutWorkers() {
    VulkanGame game;
    auto* preparation = game.rasterizer->DrawPreparationOrNull();
    REQUIRE(preparation);
    CHECK(!preparation->Enabled());
    CHECK(!preparation->Build({}));
    CHECK(!preparation->NextDraw());
    Interrupted(game); // the drawing thread reads every descriptor itself
}
// Draws `scene` prepared: `before` is the table while the workers read it, `after` when the GPU thread draws.
std::vector<RecordedDraw> DrawPrepared(VulkanGame& game, Scene& scene, const AmdGpu::Buffer& before, const AmdGpu::Buffer& after,
                                       u32 state = Vulkan::PreparedDraw::Ready) {
    CommandBuffer commands;
    commands.Draw(scene);
    auto held = game.Hold();
    scene.table[1] = before;
    game.Submit(commands);
    CHECK_IS(game.WaitPrepared(), state);
    scene.table[1] = after;
    held.reset();
    game.Finish();
    return game.Drawn();
}
void InvalidDuringPreparation() {
    VulkanGame game;
    game.Prepare(2);
    Scene scene;
    const auto valid = scene.table[1];
    CheckStreams(game.Draw(scene), scene); // builds the pipeline: workers never do
    // No shader for the null stream exists yet, so the workers leave this one to the GPU thread. The next draw makes it.
    CheckStreams(DrawPrepared(game, scene, Broken(valid), valid, Vulkan::PreparedDraw::Unavailable), scene);
    CheckStreams(DrawPrepared(game, scene, valid, Broken(valid)), scene, 1);
    CheckStreams(DrawPrepared(game, scene, Broken(valid), Broken(valid)), scene, 1);
    CheckStreams(DrawPrepared(game, scene, Broken(valid), valid), scene);
    CheckStreams(DrawPrepared(game, scene, valid, valid), scene);
    NoMisuse();
}
void TemporarilyInvalid() {
    VulkanGame game;
    Scene scene;
    const auto valid = scene.table[1];
    for (u32 frame = 0; frame < 12; ++frame) {
        const bool broken = frame % 4 == 1 || frame % 4 == 2;
        scene.table[1] = broken ? Broken(valid) : valid;
        CheckStreams(game.Draw(scene), scene, broken ? 1 : -1);
    }
    CHECK_IS(Checks::Recoveries(), 3);
}

// Addresses and attributes.
void UnmappedAddress() {
    VulkanGame game;
    Scene scene;
    scene.table[1].base_address = 0x30'0000'0000; // the GPU can address it, nothing is there
    CheckStreams(game.Draw(scene), scene, 1);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
    NoMisuse();
}
void PartlyMapped() {
    VulkanGame game;
    Scene scene;
    auto* last = reinterpret_cast<Scene::Uv*>(guest::kArena + guest::kSize) - 2; // the third vertex is past the memory
    last[0] = {0.25f, 0.5f};
    last[1] = {0.75f, 1.0f};
    scene.table[1].base_address = GuestMemory::Address(last);
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1);
    CHECK(Delivers(draws[0], 1, last, 2));
    CHECK(DeliversInput(draws[0], scene, 0) && DeliversInput(draws[0], scene, 2) && DeliversInput(draws[0], scene, 3));
    NoMisuse();
    last[0] = last[1] = {};
}
void ValidAttribute() {
    VulkanGame game;
    Scene scene(1, {{}});
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1 && draws[0].streams.size() == 1);
    CHECK(Delivers(draws[0], 0, scene.positions, 3));
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void InvalidAttribute() {
    VulkanGame game;
    for (u32 stream = 0; stream < Scene::kInputs; ++stream) {
        Interrupted(game, stream, 1 + stream); // position, texture coordinates, color, normal
    }
    CHECK_IS(Checks::Recoveries(), 4);
    NoMisuse();
}

// Submitted command buffers.
void CommandsChangedAfterSubmission() {
    VulkanGame game;
    Scene scene;
    CommandBuffer commands;
    commands.Draw(scene);
    auto* memory = GuestMemory::Take<u32>(commands.Words().size());
    std::ranges::copy(commands.Words(), memory);
    auto held = game.Hold();
    game.liverpool->SubmitGfx({memory, commands.Words().size()}, {});
    std::memset(memory, 0xFF, commands.Words().size_bytes()); // the game reuses its command memory at once
    held.reset();
    game.Finish();
    CheckStreams(game.Drawn(), scene);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void SnapshotKeepsCommands() {
    // Two frames through one piece of command memory; the descriptors are outside it and are read when they are drawn.
    VulkanGame game;
    Scene first(1), second(2);
    second.uvs[0] = {0.125f, 0.875f};
    auto* memory = GuestMemory::Take<u32>(4096);
    auto held = game.Hold();
    for (const Scene* scene : {&first, &second}) {
        CommandBuffer commands;
        commands.Draw(*scene);
        std::ranges::copy(commands.Words(), memory);
        game.liverpool->SubmitGfx({memory, commands.Words().size()}, {});
    }
    first.table[1] = Broken(first.table[1]);
    held.reset();
    game.Finish();
    auto draws = game.Drawn();
    REQUIRE(draws.size() == 2);
    CheckStreams(std::vector{draws[0]}, first, 1);
    CheckStreams(std::vector{draws[1]}, second);
}

// Concurrency.
void RecoveryWithoutDeadlock() {
    VulkanGame game;
    game.Prepare(2);
    Scene scene;
    const auto valid = scene.table[1];
    game.Draw(scene);
    std::atomic<bool> stop{false};
    std::thread guest_thread([&] {
        for (u32 i = 0; !stop; ++i) {
            const auto sharp = i % 2 ? valid : Broken(valid);
            std::atomic_ref<u64>(reinterpret_cast<u64*>(&scene.table[1])[1]).store(reinterpret_cast<const u64*>(&sharp)[1]);
        }
    });
    u32 whole = 0, drawn = 0;
    for (u32 frame = 0; frame < 200; ++frame) {
        CommandBuffer commands;
        commands.Draw(scene);
        game.Submit(commands);
        if (frame % 10 == 9) {
            game.Finish();
            for (const auto& draw : game.Drawn()) {
                ++drawn;
                // The stream is the guest's or the null one, never one's format with the other's memory.
                whole += (DeliversInput(draw, scene, 1) || ReadsZero(draw, 1)) && DeliversInput(draw, scene, 0);
            }
        }
    }
    stop = true;
    guest_thread.join();
    scene.table[1] = valid;
    CHECK_IS(drawn, 200);
    CHECK_IS(whole, 200);
    CheckStreams(game.Draw(scene), scene);
    NoMisuse();
}
void NothingUsedAfterItsEnd() {
    for (u32 round = 0; round < 5; ++round) {
        GuestMemory::Clear();
        VulkanGame game;
        game.Prepare(2);
        Scene scene;
        scene.table[1] = Broken(scene.table[1]);
        CommandBuffer commands;
        commands.Draw(scene);
        for (u32 i = 0; i < 20; ++i) {
            game.Submit(commands); // the renderer ends with these behind it
        }
    }
    NoMisuse();
}
void SnapshotMatchesBinding() {
    // The table changes between two draws of one command buffer's lifetime; each binds what it was built from.
    VulkanGame game(kRx580);
    Scene scene;
    const auto uv = scene.table[1];
    auto packed = Sharp(scene.colors, 10, 0, 4, Scene::kVertices);
    for (const auto& [sharp, format, size] : {std::tuple{uv, u32(VK_FORMAT_R32G32_SFLOAT), 8u}, std::tuple{packed, u32(VK_FORMAT_R8G8B8A8_UNORM), 4u},
                                              std::tuple{Broken(uv), u32(VK_FORMAT_R32G32B32A32_SFLOAT), 0u}}) {
        scene.table[1] = sharp;
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        const auto& stream = draws[0].streams[1];
        CHECK_IS(stream.format, format);
        CHECK_IS(stream.stride, size);
    }
    NoMisuse();
}

// Saves. The renderer and the save layer meet in guest memory and in the process.
void WithoutSave() {
    Saves saves;
    VulkanGame game;
    Scene title;
    LoadOverTable(game, title, [&](void* table) {
        CHECK(!saves.Mount("SAVEDATA00"));
        std::memset(table, 0, kTableBytes); // the game clears its buffer and has nothing to read into it
    });
    CHECK(saves.Files().empty());
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void NewSave() {
    Saves saves;
    VulkanGame game;
    Scene scene;
    const auto data = SaveData(100'000, 3);
    REQUIRE(saves.Mount("SAVEDATA00", true));
    scene.table[1] = Broken(scene.table[1]);
    CHECK_IS(game.Draw(scene).size(), 1);
    CHECK(saves.Write("GAME.DAT", data));
    CHECK_IS(game.Draw(scene).size(), 1);
    std::vector<u8> back(data.size());
    CHECK_IS(saves.Read("GAME.DAT", back.data(), back.size()), data.size());
    CHECK(back == data);
}
void ExistingSave() {
    Saves saves;
    REQUIRE(saves.Store("SAVEDATA00", std::vector<u8>(4096, 0xFF)));
    const auto files = saves.Files();
    VulkanGame game;
    Scene title;
    LoadOverTable(game, title, [&](void* table) {
        REQUIRE(saves.Mount("SAVEDATA00"));
        CHECK_IS(saves.Read("GAME.DAT", table, kTableBytes), kTableBytes);
    });
    CHECK(Checks::Rejections(Kind::VertexBuffer) >= 4);
    CHECK(saves.Files() == files);
}
// A thumbnail read from a save, drawn as the save list does, with a broken stream in the same draw first.
void Thumbnail(std::span<const u8> stored, const std::function<void(const RecordedDraw&, Scene&)>& check) {
    Saves saves;
    VulkanGame game;
    Scene scene = TexturedScene();
    auto* texels = reinterpret_cast<u8*>(scene.image.Address());
    if (!stored.empty()) {
        REQUIRE(saves.Store("SAVEDATA00", stored));
        REQUIRE(saves.Mount("SAVEDATA00"));
        CHECK_IS(saves.Read("GAME.DAT", texels, kTexture * kTexture * 4), stored.size());
    }
    const auto valid = scene.table[1];
    scene.table[1] = Broken(valid);
    CheckStreams(game.Draw(scene), scene, 1);
    scene.table[1] = valid;
    const auto draws = game.Draw(scene);
    CheckStreams(draws, scene);
    check(draws[0], scene);
    CHECK(std::ranges::equal(stored, std::span(texels, stored.size()))); // the renderer wrote nothing into the picture
    NoMisuse();
}
void ValidThumbnail() {
    Thumbnail(SaveData(kTexture * kTexture * 4, 9), [](const RecordedDraw& draw, Scene&) {
        CHECK(Samples(draw));
        CHECK_IS(Checks::Rejections(Kind::Image), 0);
    });
}
void BlackThumbnail() {
    std::vector<u8> black(kTexture * kTexture * 4);
    for (size_t i = 3; i < black.size(); i += 4) {
        black[i] = 0xFF;
    }
    Thumbnail(black, [](const RecordedDraw& draw, Scene&) {
        CHECK(Samples(draw)); // a picture like any other, not a missing one
        CHECK_IS(Checks::Rejections(Kind::Image), 0);
    });
}
void WithoutThumbnail() {
    Thumbnail({}, [](const RecordedDraw&, Scene&) {});
    GuestMemory::Clear();
    VulkanGame game;
    Scene scene = TexturedScene();
    scene.image = {};
    const auto draws = game.Draw(scene);
    CheckStreams(draws, scene);
    CHECK(!Samples(draws[0]));
    CHECK_IS(Checks::Rejections(Kind::Image), 0);
}
void InvalidThumbnail() {
    VulkanGame game;
    Scene scene = TexturedScene();
    const auto valid = scene.image;
    scene.image.data_format = 63;
    scene.image.num_format = 15;
    auto draws = game.Draw(scene);
    CheckStreams(draws, scene);
    CHECK(!Samples(draws[0]));
    CHECK(Checks::Rejections(Kind::Image) > 0);
    scene.image = valid;
    draws = game.Draw(scene);
    CheckStreams(draws, scene);
    CHECK(Samples(draws[0]));
    NoMisuse();
}
void IncompleteSaveData() {
    Saves saves;
    const std::vector<u8> half(24, 0x5A); // ends inside the second descriptor
    REQUIRE(saves.Store("SAVEDATA00", half));
    VulkanGame game;
    Scene title;
    LoadOverTable(game, title, [&](void* table) {
        REQUIRE(saves.Mount("SAVEDATA00"));
        CHECK_IS(saves.Read("GAME.DAT", table, kTableBytes), half.size());
    });
}
void SeveralSlots() {
    Saves saves;
    for (u8 slot = 0; slot < 4; ++slot) {
        REQUIRE(saves.Store(fmt::format("SAVEDATA0{}", slot).c_str(), SaveData(kTableBytes, u8(slot * 61))));
    }
    const auto files = saves.Files();
    VulkanGame game;
    Scene title;
    for (u8 slot = 0; slot < 4; ++slot) {
        LoadOverTable(game, title, [&](void* table) {
            REQUIRE(saves.Mount(fmt::format("SAVEDATA0{}", slot).c_str()));
            CHECK_IS(saves.Read("GAME.DAT", table, kTableBytes), kTableBytes);
            CHECK(std::ranges::equal(SaveData(kTableBytes, u8(slot * 61)), std::span(static_cast<const u8*>(table), kTableBytes)));
        });
    }
    CHECK(saves.Files() == files);
}
void ConsecutiveReadMounts() {
    Saves saves;
    REQUIRE(saves.Store("SAVEDATA00", std::vector<u8>(kTableBytes, 0xFF)));
    const auto files = saves.Files();
    VulkanGame game;
    Scene title;
    for (u32 i = 0; i < 6; ++i) {
        LoadOverTable(game, title, [&](void* table) {
            REQUIRE(saves.Mount("SAVEDATA00"));
            CHECK_IS(saves.Read("GAME.DAT", table, kTableBytes), kTableBytes);
            saves.Unmount();
        });
    }
    CHECK_IS(Checks::Recoveries(), 6 * Scene::kInputs);
    CHECK(saves.Files() == files);
}
void LateMount() {
    // The save is mounted and read by the game's own thread while frames are drawn.
    Saves saves;
    const auto data = SaveData(200'000, 17);
    REQUIRE(saves.Store("SAVEDATA00", data));
    VulkanGame game;
    Scene scene;
    auto* loaded = GuestMemory::Take<u8>(data.size());
    std::atomic<bool> right{false}, done{false};
    std::thread loader([&] {
        right = saves.Mount("SAVEDATA00") && saves.Read("GAME.DAT", loaded, data.size()) == s64(data.size()) &&
                std::ranges::equal(data, std::span(loaded, data.size()));
        done = true;
    });
    const auto valid = scene.table[1];
    for (u32 frame = 0; frame < 20 || !done; ++frame) {
        scene.table[1] = frame % 2 ? valid : Broken(valid);
        CheckStreams(game.Draw(scene), scene, frame % 2 ? -1 : 1);
    }
    loader.join();
    CHECK(right.load());
}
void OpeningToTitle() {
    Saves saves;
    REQUIRE(saves.Store("SAVEDATA00", std::vector<u8>(kTableBytes, 0xFF)));
    VulkanGame game;
    Scene opening = TexturedScene(1), title(2);
    for (u32 frame = 0; frame < 5; ++frame) {
        CheckStreams(game.Draw(opening), opening);
    }
    title.table = opening.table; // the title takes over the opening's memory
    std::array<AmdGpu::Buffer, Scene::kInputs> own{Sharp(title.positions, 14, 7, 16, 6), Sharp(title.uvs, 11, 7, 8, 6), Sharp(title.colors, 10, 0, 4, 6),
                                                   Sharp(title.normals, 10, 1, 4, 6)};
    REQUIRE(saves.Mount("SAVEDATA00"));
    CHECK_IS(saves.Read("GAME.DAT", title.table, kTableBytes), kTableBytes);
    CHECK_IS(game.Draw(title).size(), 1);
    for (u32 written = 1; written <= Scene::kInputs; ++written) { // the table is written one entry at a time
        std::memcpy(title.table, own.data(), written * sizeof(own[0]));
        const auto draws = game.Draw(title);
        REQUIRE(draws.size() == 1);
        for (u32 i = 0; i < Scene::kInputs; ++i) {
            CHECK(i < written ? DeliversInput(draws[0], title, i) : ReadsZero(draws[0], i));
        }
    }
    CHECK_IS(Checks::Recoveries(), Scene::kInputs);
    NoMisuse();
}
// Two draws of one command buffer, the first with a broken stream.
std::vector<RecordedDraw> DrawPair(VulkanGame& game, const Scene& broken, const Scene& other) {
    CommandBuffer commands;
    commands.Draw(broken);
    commands.Draw(other);
    game.Submit(commands);
    game.Finish();
    return game.Drawn();
}
void AddedTitleRow() {
    // Exit Game adds an indexed, textured row to the title's own geometry.
    VulkanGame game;
    Scene title(1), row = TexturedScene(2);
    title.table[1] = Broken(title.table[1]);
    row.indices = {0, 1, 2, 2, 1, 3};
    const auto draws = DrawPair(game, title, row);
    REQUIRE(draws.size() == 2);
    CheckStreams(std::vector{draws[0]}, title, 1);
    CHECK(draws[1].indexed && Samples(draws[1]));
    CHECK((draws[1].indices == std::vector<u32>{0, 1, 2, 2, 1, 3}));
    REQUIRE(draws[1].streams.size() == Scene::kInputs && draws[1].streams[0].elements.size() == 6);
    for (u32 i = 0; i < 6; ++i) {
        CHECK(std::memcmp(draws[1].streams[0].elements[i].data(), &row.positions[row.indices[i]], sizeof(Scene::Position)) == 0);
    }
}
// Icon archives replace a texture: other texels, format and size behind the same shader.
void Icons(u32 data_format, u32 width, VkFormat format) {
    VulkanGame game;
    Scene title(1), icon = TexturedScene(2);
    title.table[2] = Broken(title.table[2]);
    icon.image = Texture(GuestMemory::Take<u8>(width * width * 4), width, width, data_format, 0);
    const auto draws = DrawPair(game, title, icon);
    REQUIRE(draws.size() == 2);
    CheckStreams(std::vector{draws[0]}, title, 2);
    CheckStreams(std::vector{draws[1]}, icon);
    REQUIRE(Samples(draws[1]));
    std::scoped_lock lock{driver.mutex};
    CHECK_IS(driver.view_formats[draws[1].image_views[0]], format);
    CHECK_IS(driver.view_extents[draws[1].image_views[0]].width, width);
}
void XboxIcons() { Icons(41, 128, VK_FORMAT_BC7_UNORM_BLOCK); }
void PlayStationIcons() { Icons(10, 64, VK_FORMAT_R8G8B8A8_UNORM); }
void SkippedIntro() {
    VulkanGame game; // without the opening the title's first frame is the first of all, and may be the broken one
    Scene title = TexturedScene();
    const auto valid = title.table[1];
    title.table[1] = Broken(valid);
    CheckStreams(game.Draw(title), title, 1);
    title.table[1] = valid;
    CheckStreams(game.Draw(title), title);
}
void PlayedIntro() {
    VulkanGame game; // the title follows hundreds of frames of the opening's one full-screen picture
    Scene opening = TexturedScene(1), title(2);
    for (u32 frame = 0; frame < 300; ++frame) {
        CommandBuffer commands;
        commands.Draw(opening);
        game.Submit(commands);
    }
    game.Finish();
    CHECK_IS(game.Drawn().size(), 300);
    const auto valid = title.table[1];
    title.table[1] = Broken(valid);
    CheckStreams(game.Draw(title), title, 1);
    title.table[1] = valid;
    CheckStreams(game.Draw(title), title);
    CheckStreams(game.Draw(opening), opening);
}
void SwappedButtonPrompts() {
    // Japanese Menu Buttons only picks the other glyph: other texture coordinates in the same stream.
    VulkanGame game;
    Scene prompt = TexturedScene();
    for (const float glyph : {0.0f, 0.5f, 0.0f}) {
        for (u32 i = 0; i < Scene::kVertices; ++i) {
            prompt.uvs[i] = {glyph + float(i) / 16, float(i) / 8};
        }
        game.rasterizer->InvalidateMemory(GuestMemory::Address(prompt.uvs), sizeof(Scene::Uv) * Scene::kVertices);
        const auto valid = prompt.table[2];
        prompt.table[2] = Broken(valid);
        CheckStreams(game.Draw(prompt), prompt, 2);
        prompt.table[2] = valid;
        CheckStreams(game.Draw(prompt), prompt);
    }
}
void SavesUntouched() {
    Saves saves;
    REQUIRE(saves.Store("SAVEDATA00", SaveData(50'000, 1)));
    REQUIRE(saves.Store("SAVEDATA01", SaveData(70'000, 2)));
    const auto files = saves.Files();
    REQUIRE(saves.Mount("SAVEDATA00"));
    {
        VulkanGame game;
        for (u32 stream = 0; stream < Scene::kInputs; ++stream) {
            Interrupted(game, stream, 1 + stream);
        }
    }
    saves.Unmount();
    CHECK_IS(files.size(), 4); // two saves and their descriptions
    CHECK(saves.Files() == files);
}
void FatalGraphicsKeepsSaves() {
    Saves saves;
    const auto data = SaveData(80'000, 5);
    REQUIRE(saves.Store("SAVEDATA00", data));
    const auto files = saves.Files();
    // Another process writes a second save and is then stopped by the renderer's own assertion.
    const Child child = Run("fatal-with-save " + (saves.HostFile("SAVEDATA00").parent_path().parent_path().parent_path().parent_path().parent_path()).generic_string());
    ExpectStatus(child, 23);
    CHECK(child.Says("Unknown data_format=15 and num_format=7"));
    auto after = saves.Files();
    for (const auto& [name, bytes] : files) {
        CHECK(after[name] == bytes);
    }
    saves_start("", (saves.HostFile("SAVEDATA00").parent_path().parent_path().parent_path().parent_path().parent_path()).generic_string().c_str(), "CUSA10602");
    std::vector<u8> back(data.size());
    REQUIRE(saves.Mount("SAVEDATA01")); // what was complete before the failure is there
    CHECK_IS(saves.Read("GAME.DAT", back.data(), back.size()), data.size());
    CHECK(back == data);
}

// Every build and every simulated GPU, in complete draws.
struct Build {
    const char* serial;
    const char* version;
};
template <u32 index> void OnBuild() {
    constexpr Build builds[] = {{"CUSA19610", "01.00"}, {"CUSA19610", "01.01"}, {"CUSA19610", "01.02"}, {"CUSA19620", "01.00"},
                                {"CUSA19620", "01.01"}, {"CUSA10602", "01.00"}, {"CUSA10602", "01.03"}, {"CUSA10602", "01.04"},
                                {"CUSA18093", "01.00"}, {"CUSA19620", "01.01"}, {"CUSA19610", "01.00"}};
    const auto [serial, version] = builds[index];
    InterruptedOn(VulkanGame(kRx6600, serial, version));
    CHECK(Common::ElfInfo::Instance().GameSerial() == serial);
}
template <const Gpu& gpu> void OnGpu() { InterruptedOn(VulkanGame(gpu)); }
void DynamicInput() {
    InterruptedOn(VulkanGame(kRadeonIgpu));
    CHECK_IS(PipelinesMade(), 2); // the null stream has a shader of its own; formats are not part of the pipeline
}

// Streams of a complete draw.
void VertexBuffers() {
    const auto impossible = [](auto&& game) {
        GuestMemory::Clear();
        Scene scene;
        const std::vector<AmdGpu::Buffer> valid(scene.table, scene.table + Scene::kInputs);
        std::fill_n(scene.table, Scene::kInputs, Filled(0xFF));
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        for (u32 i = 0; i < Scene::kInputs; ++i) {
            CHECK(ReadsZero(draws[0], i));
        }
        std::ranges::copy(valid, scene.table);
        CheckStreams(game.Draw(scene), scene);
        NoMisuse();
    };
    impossible(VulkanGame());
    impossible(VulkanGame(kRx580));
    impossible(GlGame(false));
    impossible(GlGame(true));
}
void SeveralWithOneInvalid() {
    VulkanGame game(kRx580);
    for (u32 broken = 0; broken < Scene::kInputs; ++broken) {
        Scene scene(broken + 1);
        scene.table[broken] = Broken(scene.table[broken]);
        CheckStreams(game.Draw(scene), scene, int(broken));
    }
    NoMisuse();
}
void WithAttributes() {
    VulkanGame game;
    for (u32 count = 1; count <= Scene::kInputs; ++count) {
        const Scene scene(count, std::vector<FetchInput>(count));
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        CHECK_IS(draws[0].streams.size(), count);
        for (u32 i = 0; i < count; ++i) {
            CHECK(DeliversInput(draws[0], scene, i));
        }
    }
}
// Submitted while the table is valid, drawn after it was broken.
void InvalidDuringDrawing() {
    VulkanGame game;
    Scene scene;
    CheckStreams(game.Draw(scene), scene);
    CommandBuffer commands;
    commands.Draw(scene);
    auto held = game.Hold();
    game.Submit(commands);
    scene.table[1] = Broken(scene.table[1]);
    held.reset();
    game.Finish();
    CheckStreams(game.Drawn(), scene, 1);
}
void ValidThenInvalid() {
    VulkanGame game(kRx580);
    Scene scene;
    CheckStreams(game.Draw(scene), scene);
    for (u32 stream = 0; stream < Scene::kInputs; ++stream) {
        const auto valid = std::exchange(scene.table[stream], Filled(0xFF));
        CheckStreams(game.Draw(scene), scene, int(stream));
        scene.table[stream] = valid;
    }
}
void InvalidThenValid() {
    VulkanGame game(kRx580); // the session's first draw is the broken one
    Scene scene;
    const auto valid = std::exchange(scene.table[1], Filled(0xFF));
    CheckStreams(game.Draw(scene), scene, 1);
    scene.table[1] = valid;
    CheckStreams(game.Draw(scene), scene);
    CHECK_IS(Checks::Recoveries(), 1);
}
// The table's descriptors are replaced by ones of other memory while the user data stays.
void TableReplaced() {
    VulkanGame game;
    Scene scene;
    CheckStreams(game.Draw(scene), scene);
    auto* moved = GuestMemory::Take<Scene::Uv>(6);
    for (u32 i = 0; i < 6; ++i) {
        moved[i] = {float(i) + 0.125f, -float(i)};
    }
    scene.table[1].base_address = GuestMemory::Address(moved);
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1);
    CHECK(Delivers(draws[0], 1, moved, 3) && !DeliversInput(draws[0], scene, 1));
    CHECK(DeliversInput(draws[0], scene, 0) && DeliversInput(draws[0], scene, 2) && DeliversInput(draws[0], scene, 3));
}
void NoStaleHandles() {
    for (u32 session = 0; session < 3; ++session) {
        InterruptedOn(VulkanGame(session % 2 ? kRx6600 : kRx580));
    }
    NoMisuse(); // the driver records every handle it does not know, also while a session ends
}

// Backends and render sizes.
void OnVulkan() { InterruptedOn(VulkanGame()); }
void OnOpenGl() { InterruptedOn(GlGame(false)); }
void OnOpenGlEs() { InterruptedOn(GlGame(true)); } // what ANGLE turns into Direct3D 11
TsrView ViewOf(const char* aspect, const char* resolution, TsrSize display, bool wide, bool tall) {
    const TsrViewChoice choice{tsr_aspect_index(aspect), wide, tall};
    return tsr_view_select(&choice, &tsr_resolutions[tsr_resolution_index(resolution)], display, display);
}
// The size the launcher gives the game's main target for these settings, on every backend.
void AtSize(u32 width, u32 height) {
    const auto at = [&](auto&& game, auto&& check) {
        GuestMemory::Clear();
        Scene scene;
        scene.target = Target(width, height);
        const auto valid = scene.table[1];
        scene.table[1] = Broken(valid);
        CheckStreams(game.Draw(scene), scene, 1);
        scene.table[1] = valid;
        const auto draws = game.Draw(scene);
        CheckStreams(draws, scene);
        check(draws[0]);
        NoMisuse();
    };
    at(VulkanGame(), [&](const RecordedDraw& draw) {
        CHECK_IS(draw.extent.width, (width + 63) & ~63u); // the pitch the game's registers give
        CHECK(draw.extent.height >= height);
        CHECK_IS(draw.color_formats.at(0), VK_FORMAT_R8G8B8A8_UNORM);
    });
    for (const bool gles : {false, true}) {
        at(GlGame(gles), [&](const GlDraw& draw) { CHECK(!draw.targets.empty()); });
    }
}
void AtNative() {
    const auto& native = tsr_resolutions[tsr_resolution_index("native")];
    CHECK_IS(native.width, 1920);
    AtSize(u32(native.width), u32(native.height));
}
void At4K() { AtSize(3840, 2160); }
void AtUltrawide() {
    const auto view = ViewOf("21:9", "native", {3440, 1440}, true, false);
    CHECK(view.kind == TSR_ASPECT_WIDER && view.target.width > 1920);
    AtSize(u32(view.target.width), u32(view.target.height));
}
void AtTrueAspect() {
    const auto view = ViewOf("4:3", "native", {1600, 1200}, false, true);
    CHECK(view.kind == TSR_ASPECT_TALLER && view.target.height > 1080);
    AtSize(u32(view.target.width), u32(view.target.height));
}

// The pipeline store. The GPU has static vertex inputs, so the V# format is part of what is stored.
void NothingInvalidStored() {
    fixture::TempFolder cache;
    Scene scene;
    const auto valid = scene.table[1];
    {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        scene.table[1] = Broken(valid);
        CheckStreams(game.Draw(scene), scene, 1);
    }
    CHECK_IS(StoredKeys(cache.path()), 1);
    VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
    ReadStoredBack(game, 1);
    CHECK(PublishedOnlyDefinedFormats());
    scene.table[1] = valid;
    CheckStreams(game.Draw(scene), scene);
    CHECK(PublishedOnlyDefinedFormats());
    NoMisuse();
}
void RecreatedOnceCorrect() {
    fixture::TempFolder cache;
    Scene scene;
    const auto valid = scene.table[1];
    {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        scene.table[1] = Broken(valid);
        CheckStreams(game.Draw(scene), scene, 1);
        CHECK_IS(PipelinesMade(), 1);
        scene.table[1] = valid;
        CheckStreams(game.Draw(scene), scene);
        CHECK_IS(PipelinesMade(), 2);
    }
    CHECK_IS(StoredKeys(cache.path()), 2);
    VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
    ReadStoredBack(game, 2);
    CheckStreams(game.Draw(scene), scene);
    CHECK_IS(PipelinesMade(), 2); // both came from the store
}
void EarlierEntryKept() {
    fixture::TempFolder cache;
    Scene scene, other(2);
    {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        CheckStreams(game.Draw(scene), scene);
    }
    const auto before = StoredFiles(cache.path());
    {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        ReadStoredBack(game, 1);
        other.table[1] = Broken(other.table[1]);
        CheckStreams(game.Draw(other), other, 1);
    }
    auto after = StoredFiles(cache.path());
    CHECK(after.size() > before.size());
    for (const auto& [name, bytes] : before) {
        CHECK(after.contains(name) && after[name] == bytes);
    }
    VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
    ReadStoredBack(game, 2);
    CheckStreams(game.Draw(scene), scene);
}
// Something made once, when a buffer is first needed, may come late; what comes back in every batch is lost each time.
bool AddsNothingLasting(std::span<const size_t> made) {
    return std::ranges::count(made, size_t{0}) + 1 >= std::ranges::ssize(made);
}
// The handles each batch of draws leaves behind.
std::vector<size_t> HandlesOf(VulkanGame& game, const Scene& scene, u32 batches, u32 draws) {
    const auto live = [] {
        std::map<std::string, size_t> kinds;
        std::scoped_lock lock{driver.mutex};
        for (const auto& [handle, kind] : driver.live) {
            ++kinds[kind];
        }
        return kinds;
    };
    std::vector<size_t> made;
    for (u32 batch = 0; batch < batches; ++batch) {
        auto before = live();
        for (u32 i = 0; i < draws; ++i) {
            game.Draw(scene);
        }
        size_t added = 0;
        for (const auto& [kind, count] : live()) {
            if (count > before[kind]) {
                added += count - before[kind];
                std::printf("note: batch %u left %zu more of %s\n", batch, count - before[kind], kind.c_str());
            }
        }
        made.push_back(added);
    }
    return made;
}
void SameFailureSameStore() {
    CHECK(AddsNothingLasting(std::vector<size_t>{0, 0, 0}) && AddsNothingLasting(std::vector<size_t>{2, 0, 0}));
    CHECK(!AddsNothingLasting(std::vector<size_t>{1, 1, 1}) && !AddsNothingLasting(std::vector<size_t>{0, 1, 1}) && !AddsNothingLasting(std::vector<size_t>{300, 300, 300}));
    fixture::TempFolder cache;
    Scene scene;
    scene.table[1] = Broken(scene.table[1]);
    std::vector<size_t> files;
    for (u32 session = 0; session < 4; ++session) {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        if (session) {
            ReadStoredBack(game, 1);
        }
        CheckStreams(game.Draw(scene), scene, 1);
        CHECK(AddsNothingLasting(HandlesOf(game, scene, 3, 100)));
        CHECK_IS(PipelinesMade(), 1);
        files.push_back(StoredFiles(cache.path()).size());
    }
    CHECK_IS(files[1], files[3]);
}
void NoLastingFallback() {
    fixture::TempFolder cache;
    Scene scene;
    const auto valid = scene.table[1];
    {
        VulkanGame game(kRx6600, "CUSA10602", "01.00", cache.path());
        scene.table[1] = Broken(valid);
        CheckStreams(game.Draw(scene), scene, 1);
    }
    scene.table[1] = valid;
    u64 restored = 0;
    {
        VulkanGame game(kRx6600, "CUSA10602", "01.00", cache.path());
        ReadStoredBack(game, 1);
        const auto draws = game.Draw(scene);
        CheckStreams(draws, scene);
        restored = draws[0].vertex_module;
    }
    fixture::TempFolder clean;
    VulkanGame game(kRx6600, "CUSA10602", "01.00", clean.path());
    CHECK(game.Draw(scene).at(0).vertex_module == restored); // the shader of a session that never saw the failure
}
void CleanEnd() {
    fixture::TempFolder cache;
    {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        Interrupted(game);
    }
    CHECK_IS(Storage::DataBase::Instance().PendingRequests(), 0);
    CHECK_IS(std::ranges::count_if(StoredFiles(cache.path()), [](const auto& file) { return file.first.ends_with(".tmp"); }), 0);
    NoMisuse();
    VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
    ReadStoredBack(game, 2);
}

// Another program, such as a virus scanner, has a file of the store open while it is replaced.
std::shared_ptr<void> HeldByScanner(const fs::path& file) {
#ifdef _WIN32
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(handle != INVALID_HANDLE_VALUE);
    return {handle, CloseHandle};
#else
    return std::make_shared<std::ifstream>(file, std::ios::binary);
#endif
}
void StoreBesideScanner() {
    const fixture::TempFolder folder;
    const auto file = PipelineCacheFiles::LongPath(folder.path() / "profile.bin"), other = PipelineCacheFiles::LongPath(folder.path() / "new.bin");
    const std::vector<u8> before(500, 1), after(700, 2);
    std::vector<u8> read;
    for (u32 turn = 0; turn < 5; ++turn) {
        REQUIRE(!PipelineCacheFiles::WriteFileAtomically(file, before) && !PipelineCacheFiles::WriteNewFile(other, after));
        auto held = HeldByScanner(file);
#ifdef _WIN32
        CHECK_IS(PipelineCacheFiles::MoveIntoPlace(other, file).value(), ERROR_SHARING_VIOLATION); // what lost the entry
#endif
        PipelineCacheFiles::RemoveFile(other);
        std::atomic<bool> written{false};
        std::thread scanner([&] {
            while (std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()) < 2 && !written) {
                std::this_thread::yield();
            }
            held.reset();
        });
        const auto error = PipelineCacheFiles::WriteFileAtomically(file, after);
        written = true;
        scanner.join();
        CHECK_IS(error.value(), 0);
        CHECK(!PipelineCacheFiles::ReadWholeFile(file, read) && read == after);
    }
#ifdef _WIN32
    const auto held = HeldByScanner(file); // for good: the failure is told, and the old file stays
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, before).value(), ERROR_SHARING_VIOLATION);
    CHECK(!PipelineCacheFiles::ReadWholeFile(file, read) && read == after);
#endif
    CHECK_IS(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()), 1);
}

// Valid data beside impossible data.
template <u32 stream> void Preserved() {
    // One stream stays valid while each of the others is impossible in turn, on every backend.
    const auto beside = [](auto&& game) {
        GuestMemory::Clear();
        Scene scene;
        for (u32 broken = 0; broken < Scene::kInputs; ++broken) {
            if (broken == stream) {
                continue;
            }
            const auto valid = scene.table[broken];
            scene.table[broken] = Broken(valid);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            CHECK(DeliversInput(draws[0], scene, stream));
            scene.table[broken] = valid;
        }
        CheckStreams(game.Draw(scene), scene);
    };
    beside(VulkanGame());
    beside(VulkanGame(kRx580));
    beside(GlGame(false));
    beside(GlGame(true));
}
void PreservedColors() {
    Preserved<2>();
    Preserved<3>();
}
void SharedBuffer() {
    // One interleaved vertex buffer behind three descriptors; the impossible one is in the middle of it.
    struct Vertex3 { Scene::Position position; Scene::Uv uv; u32 color; };
    const auto draw = [](auto&& game) {
        GuestMemory::Clear();
        Scene scene(1, std::vector<FetchInput>(3));
        auto* vertices = GuestMemory::Take<Vertex3>(6);
        for (u32 i = 0; i < 6; ++i) {
            vertices[i] = {scene.positions[i], scene.uvs[i], scene.colors[i]};
        }
        scene.table[0] = Sharp(&vertices->position, 14, 7, sizeof(Vertex3), 6);
        scene.table[1] = Sharp(&vertices->uv, 11, 7, sizeof(Vertex3), 6);
        scene.table[2] = Sharp(&vertices->color, 10, 0, sizeof(Vertex3), 6);
        for (const bool broken : {false, true, false}) {
            scene.table[1] = Sharp(&vertices->uv, broken ? 15 : 11, 7, sizeof(Vertex3), 6);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            CHECK(DeliversInput(draws[0], scene, 0) && DeliversInput(draws[0], scene, 2));
            CHECK(broken ? ReadsZero(draws[0], 1) : DeliversInput(draws[0], scene, 1));
        }
    };
    draw(VulkanGame());
    draw(VulkanGame(kRx580));
    draw(GlGame(false));
    draw(GlGame(true));
    NoMisuse();
}
void NextDrawClean() {
    // Both draws in one command buffer, so nothing is reset between them.
    const auto pair = [](auto&& game) {
        GuestMemory::Clear();
        Scene broken(1), next(2);
        for (u32 i = 0; i < Scene::kInputs; ++i) {
            broken.table[i] = i % 2 ? Broken(broken.table[i]) : Filled(0xFF);
        }
        CommandBuffer commands;
        commands.Draw(broken);
        commands.Draw(next);
        game.Submit(commands);
        game.Finish();
        return std::pair{std::move(next), 0};
    };
    {
        VulkanGame game;
        const auto [next, unused] = pair(game);
        const auto draws = game.Drawn();
        REQUIRE(draws.size() == 2);
        CheckStreams(std::vector{draws[1]}, next);
    }
    for (const bool gles : {false, true}) {
        GlGame game(gles);
        const auto [next, unused] = pair(game);
        REQUIRE(gl_driver.draws.size() == 2);
        CheckStreams(std::vector{gl_driver.draws[1]}, next);
    }
    NoMisuse();
}
void LegitimateNull() {
    // An unused attribute (format 0) keeps the constants its swizzle selects, and a null address reads as zeros.
    VulkanGame game;
    Scene scene;
    auto unused = Sharp(scene.uvs, 0, 0, 8, 6);
    unused.dst_sel_x = unused.dst_sel_y = unused.dst_sel_z = 0;
    unused.dst_sel_w = 1;
    auto ones = unused;
    ones.dst_sel_x = ones.dst_sel_y = ones.dst_sel_z = 1;
    scene.table[1] = unused;
    const u64 zeros_module = game.Draw(scene).at(0).vertex_module;
    scene.table[1] = ones;
    const u64 ones_module = game.Draw(scene).at(0).vertex_module;
    CHECK(zeros_module != ones_module);
    scene.table[1] = Sharp(nullptr, 11, 7, 8, 6);
    CheckStreams(game.Draw(scene), scene, 1);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void FirstNextValidDraw() {
    // Broken for one draw only: the very next one is whole, on both kinds of vertex input.
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        Scene scene;
        Interrupted(game, 0);
        const u64 module = game.Draw(scene).at(0).vertex_module;
        scene.table[0] = Broken(scene.table[0]);
        game.Draw(scene);
        scene.table[0] = Sharp(scene.positions, 14, 7, 16, 6);
        CHECK(game.Draw(scene).at(0).vertex_module == module);
    }
}
void TextureRecovered() {
    InvalidThumbnail();
    for (const bool gles : {false, true}) {
        GuestMemory::Clear();
        GlGame game(gles);
        Scene scene = TexturedScene();
        const auto valid = scene.image;
        const auto bound = [&] {
            const auto draws = game.Draw(scene);
            CheckStreams(draws, scene);
            return draws[0].textures;
        };
        const auto good = bound();
        scene.image.data_format = 63;
        const auto bad = bound();
        scene.image = valid;
        CHECK(bound() == good);
        CHECK(bad != good);
    }
    NoMisuse();
}
void TargetRecovered() {
    VulkanGame game;
    Scene scene;
    const auto valid = scene.target;
    CHECK_IS(game.Draw(scene).at(0).color_formats.at(0), VK_FORMAT_R8G8B8A8_UNORM);
    scene.target.info.format = 15;
    scene.target.info.number_type = 7;
    for (const auto& draw : game.Draw(scene)) {
        CHECK(std::ranges::all_of(draw.color_formats, [](u32 format) { return format == 0; }));
    }
    CHECK(Checks::Rejections(Kind::ColorBuffer) > 0);
    scene.target = valid;
    const auto draws = game.Draw(scene);
    CheckStreams(draws, scene);
    CHECK_IS(draws[0].color_formats.at(0), VK_FORMAT_R8G8B8A8_UNORM);
    NoMisuse();
}
void SamplerRecovered() {
    VulkanGame game;
    Scene scene = TexturedScene();
    const auto valid = scene.sampler;
    CHECK_IS(SamplerOf(game.Draw(scene).at(0)).magFilter, VK_FILTER_LINEAR);
    scene.sampler.raw1 |= u64{3} << 26;
    const auto draws = game.Draw(scene);
    CheckStreams(draws, scene);
    CHECK_IS(SamplerOf(draws[0]).magFilter, VK_FILTER_LINEAR); // only the reserved field changes
    CHECK_IS(SamplerOf(draws[0]).mipmapMode, VK_SAMPLER_MIPMAP_MODE_NEAREST);
    scene.sampler = valid;
    CHECK_IS(SamplerOf(game.Draw(scene).at(0)).magFilter, VK_FILTER_LINEAR);
    CHECK(Checks::Rejections(Kind::Sampler) > 0);
    CHECK_IS(Checks::Recoveries(), 1);
    NoMisuse();
}
// Every V# the untouched conversion table has a host format for, in every stride class and order of the bindings: the
// driver receives that format, the V#'s stride and the guest's bytes, and nothing is reported.
void EveryValidStream(const Gpu& gpu) {
    VulkanGame game(gpu);
    std::mt19937 random{0x13};
    auto* bytes = GuestMemory::Take<u8>(4096);
    for (u32 i = 0; i < 4096; ++i) {
        bytes[i] = u8(random());
    }
    Scene scene;
    u32 drawn = 0, wrong = 0;
    for (u32 data = 1; data < 15; ++data) {
        for (u32 number = 0; number < 8; ++number) {
            const auto format = TrySurfaceFormat(Vsharp(data, number).GetDataFmt(), Vsharp(data, number).GetNumberFmt());
            if (format == vk::Format::eUndefined || !AmdGpu::HasNumberConversion(AmdGpu::NumberFormat(number), AmdGpu::DataFormat(data))) {
                continue;
            }
            const u32 size = FormatBytes(u32(format));
            for (const u32 stride : {size, size + 4, 64u}) {
                const u32 at = random() % 64 * 4;
                scene.table[1] = Sharp(bytes + at, data, number, stride, 8 + random() % 24);
                const auto draws = game.Draw(scene);
                ++drawn;
                if (draws.size() != 1) {
                    ++wrong;
                    continue;
                }
                const auto& stream = draws[0].streams[1];
                bool right = stream.format == u32(format) && stream.stride == stride && !stream.null && stream.elements.size() == 3 &&
                             DeliversInput(draws[0], scene, 0) && DeliversInput(draws[0], scene, 2) && DeliversInput(draws[0], scene, 3);
                for (u32 i = 0; right && i < 3; ++i) {
                    right = std::memcmp(stream.elements[i].data(), bytes + at + i * stride, size) == 0;
                }
                wrong += !right;
            }
        }
    }
    CHECK_IS(wrong, 0);
    CHECK(drawn > 150);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
    std::printf("  %u streams of valid formats on %s\n", drawn, gpu.name);
    NoMisuse();
}
void EveryValidDynamic() { EveryValidStream(kRx6600); }
void EveryValidStatic() { EveryValidStream(kRx580); }
void FinalParameters() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        Scene scene(1, {{.rate = 0}, {.rate = 1}, {.rate = 2}, {.rate = 3}});
        scene.step_rates = {2, 3};
        scene.count = 4;
        scene.instances = 6;
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1 && draws[0].streams.size() == 4);
        struct Expected { u32 format, stride, divisor, elements; bool per_instance; };
        const std::array<Expected, 4> expected{{{VK_FORMAT_R32G32B32A32_SFLOAT, 16, 1, 4, false}, {VK_FORMAT_R32G32_SFLOAT, 8, 2, 3, true},
                                                {VK_FORMAT_R8G8B8A8_UNORM, 4, 3, 2, true}, {VK_FORMAT_R8G8B8A8_SNORM, 4, 1, 6, true}}};
        for (u32 i = 0; i < 4; ++i) {
            const auto& stream = draws[0].streams[i];
            CHECK_IS(stream.location, i);
            CHECK_IS(stream.format, expected[i].format);
            CHECK_IS(stream.stride, expected[i].stride);
            CHECK_IS(stream.per_instance, expected[i].per_instance);
            CHECK_IS(stream.elements.size(), expected[i].elements);
            if (expected[i].per_instance) {
                CHECK_IS(stream.divisor, expected[i].divisor);
            }
        }
        CHECK_IS(draws[0].count, 4);
        CHECK_IS(draws[0].instances, 6);
        CHECK(Delivers(draws[0], 1, scene.uvs, 3) && Delivers(draws[0], 2, scene.colors, 2) && Delivers(draws[0], 3, scene.normals, 6));
    }
}
void IdentityKept() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        Scene scene;
        const auto first = game.Draw(scene).at(0);
        // Another address, count and stride are the same pipeline; another swizzle is another shader.
        auto* moved = GuestMemory::Take<Scene::Uv>(32);
        scene.table[1] = Sharp(moved, 11, 7, 16, 9);
        const auto same = game.Draw(scene).at(0);
        CHECK(same.pipeline == first.pipeline && same.vertex_module == first.vertex_module);
        scene.table[1].dst_sel_x = 5;
        CHECK(game.Draw(scene).at(0).vertex_module != first.vertex_module);
        scene.table[1] = Broken(scene.table[1]);
        CHECK(game.Draw(scene).at(0).pipeline != first.pipeline);
        scene.table[1] = Sharp(scene.uvs, 11, 7, 8, 6);
        CHECK(game.Draw(scene).at(0).pipeline == first.pipeline);
    }
}

// The start-up line.
void LogWithoutWorkers() {
    const Child child = Run("log-workers-0");
    ExpectStatus(child, 0);
    CHECK(child.Says("early draw preparation off: no workers and no scanner started"));
    CHECK(!child.Says("+1 scanner") && !child.Says("scanner started,") && !child.Says("preparation on"));
}
void LogWithWorkers() {
    const Child child = Run("log-workers-2");
    ExpectStatus(child, 0);
    CHECK(child.Says("early draw preparation on: 2 workers and 1 scanner started"));
}

// The counterproofs' own isolation.
std::string FileText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
void NoDefectHere() {
    // This program links the renderer's own object; only the other one carries defects.
    CHECK(!kDefective);
    const std::string mark = std::string("defect %d of ") + "the counterproofs is in force";
    CHECK(FileText(g_program).find(mark) == std::string::npos);
    CHECK(FileText(DefectProgram()).find(mark) != std::string::npos);
    const Child refused = Run("report", "--defect 151");
    CHECK(refused.status != 0 && refused.Says("no defects in this program"));
    CHECK_IS(Run("report").status, 0);
}
void DefectsApart() {
    // Six at once without a renderer; with one, which takes a gigabyte, a correct and a defective process at a time.
    const auto at_once = [](u32 count, int defect, const char* what) {
        std::vector<Child> children(count);
        std::vector<std::thread> threads;
        for (u32 i = 0; i < count; ++i) {
            threads.emplace_back([&, i] { children[i] = i % 2 ? RunDefect(defect, what) : Run(what); });
        }
        for (auto& thread : threads) {
            thread.join();
        }
        for (u32 i = 0; i < count; ++i) {
            CHECK_IS(children[i].status, i % 2);
        }
    };
    at_once(6, 152, "read");
    for (u32 round = 0; round < 3; ++round) {
        at_once(2, 163, "report");
    }
    Interrupted(*std::make_unique<VulkanGame>());
}
void DefectsForgotten() {
    for (u32 round = 0; round < 3; ++round) {
        CHECK_IS(Run("report").status, 0);
        CHECK_IS(RunDefect(164, "report").status, 1);
    }
    CHECK_IS(Run("report").status, 0);
}
void NoLockOnValid() {
    // A rejection holds the diagnostics' lock while it waits for the output, which this thread keeps to itself.
    Checks::Reset();
    Vertex broken({Reported()}, 0xBAD), good({Good()}, 0x600D);
#ifdef _WIN32
    _lock_file(stdout);
#else
    flockfile(stdout);
#endif
    std::thread rejecting([&] { broken.Read(0); });
    while (Checks::Rejections(Kind::VertexBuffer) == 0) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::atomic<u32> read{0};
    std::thread reading([&] {
        for (u32 i = 0; i < 100'000; ++i) {
            read += Same(good.Read(0), Good());
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (read < 100'000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    const u32 finished = read;
#ifdef _WIN32
    _unlock_file(stdout);
#else
    funlockfile(stdout);
#endif
    rejecting.join();
    reading.join();
    CHECK_IS(finished, 100'000);
}
void ManyFailures() {
    const Child child = Run("many-failures");
    ExpectStatus(child, 0);
    const size_t lines = Times(child, "GPU: guest");
    CHECK(child.Says("guest vertex buffer rejected") && child.Says("guest texture rejected") && child.Says("guest color target rejected"));
    CHECK(lines < 6 * (Checks::MostNotes + 12)); // of 96000 failures
}
void PlayersProfile() {
    // What the report says of the player's session, as far as a simulated driver goes.
    Saves saves("CUSA10602");
    REQUIRE(saves.Store("SAVEDATA00", SaveData(60'000, 13)));
    const auto files = saves.Files();
    fixture::TempFolder cache;
    Scene opening = TexturedScene(1), title(2);
    title.target = Target(1920, 1080);
    {
        VulkanGame game(kRx6600, "CUSA10602", "01.00", cache.path());
        CHECK(!game.rasterizer->DrawPreparationOrNull()->Enabled());
        CHECK(driver.gpu.dynamic_inputs);
        for (u32 frame = 0; frame < 30; ++frame) {
            CheckStreams(game.Draw(opening), opening);
        }
        REQUIRE(saves.Mount("SAVEDATA00"));
        const auto valid = title.table[1];
        title.table[1] = Broken(valid);
        CheckStreams(game.Draw(title), title, 1);
        CheckStreams(game.Draw(opening), opening);
        title.table[1] = valid;
        const auto draws = game.Draw(title);
        CheckStreams(draws, title);
        CHECK_IS(draws[0].extent.width, 1920);
        saves.Unmount();
        CHECK_IS(Checks::Recoveries(), 1);
    }
    NoMisuse();
    CHECK(saves.Files() == files);
    {
        VulkanGame game(kRx6600, "CUSA10602", "01.00", cache.path());
        CHECK(WaitWarmUp(game).loaded >= 2);
        CheckStreams(game.Draw(title), title);
    }
    const Child child = Run("report");
    CHECK(child.Says("guest vertex buffer rejected: no host format (data_format=15 num_format=7"));
    CHECK(child.Says("guest vertex buffer valid again"));
}
