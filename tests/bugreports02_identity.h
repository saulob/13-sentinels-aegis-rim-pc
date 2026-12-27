// Report 13S-V7K86M: what makes two vertex shaders the same one, in memory, in the pipeline store and while the game
// rewrites its descriptors; the supported builds and simulated GPUs; and the counterproofs. Part of bugreports02_tests.cpp.
#pragma once

#include "bugreports02_formats.h"

// ---------------------------------------------------------------- identity ---

using Blob = std::vector<u8>;
constexpr u64 kEveryAttributeStored = 0xa05b071d1b60ec0b; // the hash of what is stored of every vertex format

/// A scene's vertex shader as the renderer specializes and compiles it, without a renderer around it.
class Stage {
public:
    explicit Stage(const Scene& scene) : regs_(std::make_unique<AmdGpu::Regs>(scene.Regs())) {
        const auto params = AmdGpu::GetParams(regs_->vs_program);
        info_ = std::make_unique<Shader::Info>(Shader::HwStage::Vertex, Shader::SwStage::Vertex, params);
        info_->has_fetch_shader = true; // as translating it finds
        code_ = params.code;
        runtime_.Initialize(Shader::HwStage::Vertex, Shader::SwStage::Vertex);
        runtime_.props.num_user_data = regs_->vs_program.settings.num_user_regs;
        runtime_.props.num_input_vgprs = regs_->vs_program.settings.vgpr_comp_cnt;
        runtime_.props.num_allocated_vgprs = regs_->vs_program.NumVgprs();
        runtime_.sw.vs.step_rate_0 = scene.step_rates[0];
        runtime_.sw.vs.step_rate_1 = scene.step_rates[1];
        profile_.subgroup_size = 64;
    }
    Shader::StageSpecialization Specialize() const { return {*info_, runtime_, profile_, {}}; }
    std::vector<u32> Compile() {
        const Shader::Gcn::StableFetchInputs inputs{*info_};
        const auto program = Shader::TranslateProgram(code_, pools_, *info_, runtime_, profile_);
        Shader::Backend::Bindings binding{};
        return Shader::Backend::SPIRV::EmitSPIRV(profile_, runtime_, program, binding);
    }

private:
    std::unique_ptr<AmdGpu::Regs> regs_;
    std::unique_ptr<Shader::Info> info_;
    std::span<const u32> code_;
    Shader::RuntimeInfo runtime_{};
    Shader::Profile profile_{};
    Shader::Pools pools_;
};
/// The specialization of one guest shader with this V# in input 1.
Shader::StageSpecialization SpecOf(FormatScene& scene, const AmdGpu::Buffer& sharp) {
    scene.table[1] = sharp;
    return Stage(scene).Specialize();
}
Shader::StageSpecialization SpecOf(FormatScene& scene, GuestFormat format) { return SpecOf(scene, StreamOf(format, scene.positions)); }
Blob Serialized(const Shader::StageSpecialization& spec) {
    Serialization::Archive ar;
    spec.Serialize(ar);
    return ar.TakeOff();
}
struct Variant {
    GuestFormat format;
    Shader::StageSpecialization spec;
    std::vector<u32> code;
};
/// Every format through one guest shader: its specialization and the code it needs.
std::vector<Variant> EveryVariant(FormatScene& scene) {
    std::vector<Variant> variants;
    for (const auto format : EveryVertexFormat()) {
        scene.table[1] = StreamOf(format, scene.positions);
        Stage stage(scene);
        variants.push_back({format, stage.Specialize(), stage.Compile()});
    }
    return variants;
}
void DifferentCodeDifferentSpecialization() {
    FormatScene scene;
    const auto variants = EveryVariant(scene);
    u32 pairs = 0;
    for (const auto& one : variants) {
        for (const auto& other : variants) {
            if (one.code != other.code) {
                ++pairs;
                IS(!(one.spec == other.spec), fmt::format("{} and {} need different code and specializations", NameOf(one.format), NameOf(other.format)));
            }
        }
    }
    CHECK(pairs > 1000);
}
void EqualCodeEqualSpecialization() {
    FormatScene scene;
    const auto variants = EveryVariant(scene);
    u32 pairs = 0;
    for (const auto& one : variants) {
        for (const auto& other : variants) {
            if (one.code == other.code && !(one.format == other.format)) {
                ++pairs;
                IS(one.spec == other.spec, fmt::format("{} and {} share their code and a specialization", NameOf(one.format), NameOf(other.format)));
            }
        }
    }
    CHECK(pairs > 100);
}
void EqualityAndHash() {
    FormatScene scene;
    std::vector<Shader::VsAttribSpecialization> attributes;
    for (const auto& variant : EveryVariant(scene)) {
        attributes.push_back(variant.spec.vs_attribs.at(1));
    }
    for (const auto& a : attributes) {
        for (const auto& b : attributes) {
            // Equal exactly when their bytes, which are what is stored, are.
            CHECK((a == b) == (std::memcmp(&a, &b, sizeof(a)) == 0) && (a == b) == (b == a));
        }
    }
    Vulkan::GraphicsPipelineKey one, other;
    const std::hash<Vulkan::GraphicsPipelineKey> hash;
    for (const auto format : EveryVertexFormat()) {
        one.vertex_buffer_formats[1] = other.vertex_buffer_formats[1] = vk::Format(HostFormatOf(format));
        CHECK(one == other && hash(one) == hash(other));
        other.stage_hashes[0] ^= 1;
        CHECK(!(one == other));
        other.stage_hashes[0] ^= 1;
    }
}
void RelevantChanges() {
    FormatScene scene;
    const auto base = StreamOf({k8x4, kUint}, scene.positions);
    const auto spec = SpecOf(scene, base);
    const auto differs = [&](const char* what, auto&& change) {
        auto sharp = base;
        change(sharp);
        IS(!(SpecOf(scene, sharp) == spec), std::string("the specialization follows ") + what);
    };
    differs("the number format", [](auto& sharp) { sharp.num_format = kUscaled; });
    differs("the number class", [](auto& sharp) { sharp.num_format = kSint; });
    differs("a component selector", [](auto& sharp) { sharp.dst_sel_x = 5; });
    differs("a constant selector", [](auto& sharp) { sharp.dst_sel_w = 1; });
    const auto fetched = [&](const std::vector<FetchInput>& inputs) {
        scene.table[1] = base;
        u32* const own = std::exchange(scene.fetch, WriteFetch(inputs));
        const auto changed = Stage(scene).Specialize();
        scene.fetch = own;
        return changed;
    };
    CHECK(fetched({{}, {}}) == spec); // another fetch shader with the same instructions
    CHECK(!(fetched({{}, {.offset = 4}}) == spec));
    CHECK(!(fetched({{}, {.rate = 3}}) == spec));
    CHECK(!(fetched({{}, {.data_format = k8x4, .num_format = kUscaled}}) == spec));
    CHECK(!(fetched({{}, {.data_format = k8x4, .num_format = kUint}}) == fetched({{}, {.data_format = k8x4, .num_format = kUscaled}})));
}
void IrrelevantChanges() {
    FormatScene scene;
    for (const auto format : {kFloats, kUscaled16, kSint16}) {
        const auto base = StreamOf(format, scene.positions);
        const auto spec = SpecOf(scene, base);
        const auto bytes = Serialized(spec);
        const auto same = [&](const char* what, auto&& change) {
            auto sharp = base;
            change(sharp);
            const auto changed = SpecOf(scene, sharp);
            IS(changed == spec && Serialized(changed) == bytes, std::string("the specialization does not follow ") + what);
        };
        same("the address", [&](auto& sharp) { sharp.base_address = GuestMemory::Address(scene.uvs); });
        same("the stride", [](auto& sharp) { sharp.stride = 48; });
        same("the number of records", [](auto& sharp) { sharp.num_records = 2; });
        same("the element size", [](auto& sharp) { sharp.element_size = 1; });
        same("the index stride", [](auto& sharp) { sharp.index_stride = 2; });
    }
}
void OtherAddress() {
    OnEveryBackend([](auto& game) {
        FormatScene scene, copied; // the same guest shader at another address, with a fetch shader and a table of its own
        for (const auto format : {kUscaled16, kFloats}) {
            const auto here = DrawInTurn(game, scene, {format})[0], there = DrawInTurn(game, copied, {format}, 1)[0];
            CHECK(here.shader == there.shader && here.pipeline == there.pipeline);
        }
    });
}
void OtherContents() {
    OnEveryBackend([](auto& game) {
        FormatScene scene;
        std::vector<Shown> shown;
        for (u32 seed = 1; seed <= 6; ++seed) {
            std::mt19937 random(seed);
            const u8* data = Pack(kSscaled16, [&](u32 width, u32, u32) { return u32(random()) & ((1u << width) - 1); });
            scene.table[1] = StreamOf(kSscaled16, data);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            shown.push_back(Show(draws[0], 1));
            CheckNumbers(shown.back(), kSscaled16, data, UsualSelectors(kSscaled16));
        }
        CHECK_IS(Different(shown), 1);
    });
}

// Memory as an earlier use left it.
template <typename T> class UsedMemory {
public:
    template <typename Fill, typename Make> UsedMemory(Fill& fill, const Make& make) {
        for (auto& byte : storage_) {
            byte = std::byte(fill());
        }
        object_ = new (storage_) T(make());
    }
    ~UsedMemory() { object_->~T(); }
    UsedMemory(const UsedMemory&) = delete;
    UsedMemory& operator=(const UsedMemory&) = delete;
    T& operator*() { return *object_; }
    T* operator->() { return object_; }

private:
    alignas(T) std::byte storage_[sizeof(T)];
    T* object_;
};
template <typename Fill> void SameInUsedMemory(Fill fill) {
    FormatScene scene;
    for (const auto format : EveryVertexFormat()) {
        scene.table[1] = StreamOf(format, scene.positions);
        const Stage stage(scene);
        const auto reference = stage.Specialize();
        UsedMemory<Shader::StageSpecialization> made(fill, [&] { return stage.Specialize(); });
        UsedMemory<Shader::StageSpecialization> copied(fill, [&]() -> const Shader::StageSpecialization& { return *made; });
        CHECK(*made == reference && *copied == reference);
        CHECK(Serialized(*made) == Serialized(reference) && Serialized(*copied) == Serialized(reference));
    }
    const auto key = [] {
        Vulkan::GraphicsPipelineKey made;
        made.stage_hashes[0] = 0x13;
        made.vertex_buffer_formats[1] = vk::Format::eR16G16B16A16Uint;
        made.num_samples = 1;
        made.prim_type = AmdGpu::PrimitiveType::TriangleList;
        return made;
    };
    const auto reference = key();
    UsedMemory<Vulkan::GraphicsPipelineKey> made(fill, key), copied(fill, [&]() -> const Vulkan::GraphicsPipelineKey& { return *made; }), assigned(fill, [] { return Vulkan::GraphicsPipelineKey{}; });
    *assigned = *copied;
    for (auto* one : {&made, &copied, &assigned}) {
        CHECK(std::memcmp(&**one, &reference, sizeof(reference)) == 0);
        CHECK(std::hash<Vulkan::GraphicsPipelineKey>{}(**one) == std::hash<Vulkan::GraphicsPipelineKey>{}(reference));
        Serialization::Archive ar, other;
        (*one)->Serialize(ar);
        reference.Serialize(other);
        CHECK(ar.TakeOff() == other.TakeOff());
    }
}
template <u8... byte> void InFilledMemory() { (SameInUsedMemory([] { return byte; }), ...); }
void InClearAndRandomMemory() {
    InFilledMemory<0>();
    for (u32 seed = 1; seed <= 4; ++seed) {
        SameInUsedMemory([random = std::mt19937(seed)]() mutable { return u8(random()); });
    }
}
void SpecializationCopies() {
    FormatScene scene;
    for (const auto format : kEveryConversion) {
        const auto spec = SpecOf(scene, format);
        auto copy = spec;
        CHECK(copy == spec);
        const auto moved = std::move(copy);
        CHECK(moved == spec && Serialized(moved) == Serialized(spec));
        Shader::StageSpecialization assigned = SpecOf(scene, kFloats);
        assigned = spec;
        CHECK(assigned == spec && assigned.vs_attribs.at(1).num_conversion == u8(Vsharp(format.data, format.number).GetNumberConversion()));
    }
}
void SpecializationStoredAndRestored() {
    FormatScene scene;
    const auto variants = EveryVariant(scene);
    std::vector<Shader::StageSpecialization> restored;
    for (const auto& variant : variants) {
        Serialization::Archive ar(Serialized(variant.spec));
        auto& back = restored.emplace_back();
        back.info = variant.spec.info;
        back.Deserialize(ar);
        CHECK(!back.HasUnknownConversions());
        CHECK(Serialized(back) == Serialized(variant.spec));
    }
    for (size_t i = 0; i < variants.size(); ++i) {
        for (size_t j = 0; j < variants.size(); ++j) {
            CHECK((restored[i] == variants[j].spec) == (variants[i].spec == variants[j].spec));
        }
    }
}
void SameOnBothPlatforms() {
    // What a stored specialization says of every format; Windows and Linux compare with the same constant.
    FormatScene scene;
    Blob all;
    for (const auto format : EveryVertexFormat()) {
        const auto attribute = SpecOf(scene, format).vs_attribs.at(1);
        const auto* bytes = reinterpret_cast<const u8*>(&attribute);
        all.insert(all.end(), bytes, bytes + sizeof(attribute));
    }
    const auto uscaled = SpecOf(scene, kUscaled16).vs_attribs.at(1);
    constexpr std::array<u8, 12> stored{0, 0, 0, 0, 2, 4, 5, 6, 7, 1, 0, 0};
    CHECK(std::memcmp(&uscaled, stored.data(), sizeof(uscaled)) == 0);
    const u64 hash = PipelineCachePolicy::Fnv1a(all);
    IS(hash == kEveryAttributeStored, fmt::format("the stored attributes of {} formats: {:#x}", EveryVertexFormat().size(), hash));
    CHECK_IS(HashCombine(u64{0x5CE0001}, u64{1}), 0x5CE0001 ^ (1 + 0x9e3779b9 + (u64{0x5CE0001} << 12) + (u64{0x5CE0001} >> 4)));
}
void AttributeOrder() {
    FormatScene scene(1, 3);
    const auto both = [&](GuestFormat first, GuestFormat second) {
        scene.table[1] = StreamOf(first, scene.positions);
        scene.table[2] = StreamOf(second, scene.positions);
        return Stage(scene).Specialize();
    };
    CHECK(!(both(kUint16, kUscaled16) == both(kUscaled16, kUint16)));
    CHECK(both(kUscaled16, kUscaled16) == both({k8x4, kUscaled}, kUscaled16)); // equivalent ones may trade places
    OnEveryBackend([](auto& game) {
        FormatScene drawn(1, 4);
        const auto one = DrawTogether(game, drawn, {kUint16, kUscaled16, kFloats}), other = DrawTogether(game, drawn, {kUscaled16, kUint16, kFloats});
        CHECK(one.shader != other.shader);
    });
}
void HashCollisions() {
    // Every key in one bucket: only equality is left to tell them apart, as among the permutations of one shader.
    struct OneBucket {
        size_t operator()(const Vulkan::GraphicsPipelineKey&) const noexcept { return 13; }
    };
    tsl::robin_map<Vulkan::GraphicsPipelineKey, u32, OneBucket> pipelines;
    std::map<u32, Vulkan::GraphicsPipelineKey> keys;
    for (const auto format : EveryVertexFormat()) {
        Vulkan::GraphicsPipelineKey key;
        key.vertex_buffer_formats[1] = vk::Format(HostFormatOf(format));
        pipelines.emplace(key, HostFormatOf(format));
        keys.emplace(HostFormatOf(format), key);
    }
    CHECK(pipelines.size() == keys.size() && keys.size() > 20);
    for (const auto& [format, key] : keys) {
        CHECK_IS(pipelines.at(key), format);
    }
    VulkanGame game;
    FormatScene scene; // one program hash for all of these
    const auto first = DrawInTurn(game, scene, kEveryConversion);
    auto reversed = kEveryConversion;
    std::ranges::reverse(reversed);
    const auto again = DrawInTurn(game, scene, reversed);
    for (size_t i = 0; i < first.size(); ++i) {
        CHECK(first[i].shader == again[first.size() - 1 - i].shader);
    }
}

// ------------------------------------------------------- the pipeline store ---

/// A session over a store that outlives it, once its warm-up is done.
class StoredGame : public VulkanGame {
public:
    explicit StoredGame(const fs::path& cache, const Gpu& gpu = kRx580, const char* serial = "CUSA10602", const char* version = "01.00")
        : VulkanGame(gpu, serial, version, cache) {
        const auto now = Probe::Counts(Pipelines());
        if (now.reading || now.total) {
            counts = WaitWarmUp(*this);
        }
        g_store = fmt::format("{} read, {} loaded, {} rejected", counts.read, counts.loaded, counts.rejected);
        std::scoped_lock lock{driver.mutex};
        g_restored_until = driver.next;
    }
    ~StoredGame() {
        Finish();
        // At the end the renderer writes for two seconds at most; a busy disk must not decide what the store has.
        while (Storage::DataBase::Instance().PendingRequests()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        g_store = "no store of an earlier session";
        g_restored_until = 0;
    }
    Vulkan::WarmUpCounts counts{};
};
/// Pipelines this session had to compile because the store did not have them.
size_t Compiled(const StoredGame& game) { return PipelinesMade() - game.counts.loaded; }

Blob ReadBlob(const fs::path& file) {
    const std::string text = fixture::Read(file);
    Blob bytes(text.begin(), text.end());
    CHECK(PipelineCachePolicy::Unseal(bytes) == PipelineCachePolicy::BlobState::Intact);
    return bytes;
}
void WriteBlob(const fs::path& file, Blob bytes) {
    PipelineCachePolicy::Seal(bytes);
    fixture::Write(file, std::string(bytes.begin(), bytes.end()));
}
std::vector<fs::path> FilesOf(const fs::path& cache, std::string_view extension) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(fixture::Long(cache))) {
        if (entry.is_regular_file() && entry.path().extension() == extension) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}
/// One stored vertex shader: the specialization it is filed under and its code.
struct StoredStage {
    fs::path file;
    u32 version = 0;
    size_t index = 0;
    std::unique_ptr<Shader::Info> info = std::make_unique<Shader::Info>();
    Shader::StageSpecialization spec{};
    std::vector<u32> code{};
};
std::vector<StoredStage> StoredStages(const fs::path& cache) {
    std::vector<StoredStage> stages;
    for (const auto& file : FilesOf(cache, ".meta")) {
        StoredStage stage{.file = file};
        Blob bytes = ReadBlob(file);
        std::memcpy(&stage.version, bytes.data(), sizeof(stage.version));
        Serialization::Archive ar(std::move(bytes));
        std::optional<Shader::Gcn::FetchShaderData> fetch;
        stage.spec.info = stage.info.get();
        REQUIRE(Vulkan::LoadShaderMeta(ar, *stage.info, fetch, stage.spec, stage.index));
        if (stage.info->sw_stage != Shader::SwStage::Vertex) {
            continue;
        }
        const Blob code = ReadBlob(file.parent_path() / fmt::format("{:#018x}_{}.spv", stage.info->pgm_hash, stage.index));
        stage.code.resize(code.size() / sizeof(u32));
        std::memcpy(stage.code.data(), code.data(), code.size());
        stages.push_back(std::move(stage));
    }
    return stages;
}
/// Every stored shader converts what its specialization says, and no two are filed under one specialization.
void CheckStoredStages(const fs::path& cache, size_t expected) {
    const auto stages = StoredStages(cache);
    CHECK_IS(stages.size(), expected);
    for (const auto& stage : stages) {
        Operations asked{};
        for (const auto& attribute : stage.spec.vs_attribs) {
            const auto one = OperationsFor(NumberConversion(attribute.num_conversion));
            asked.from_unsigned += one.from_unsigned;
            asked.from_signed += one.from_signed;
        }
        const auto has = OperationsOf(stage.code);
        IS(has == asked, fmt::format("a stored shader converts as its specialization says: shader {:x} permutation {}: {}/{} operations, {}/{} asked", stage.info->pgm_hash, stage.index,
                                     has.from_unsigned, has.from_signed, asked.from_unsigned, asked.from_signed));
        for (const auto& other : stages) {
            CHECK(&other == &stage || other.info->pgm_hash != stage.info->pgm_hash || !(other.spec == stage.spec));
        }
    }
}
/// The store as the version before num_conversion wrote it, with whatever the structure's padding held.
void ToEarlierVersion(const fs::path& cache) {
    for (auto& stage : StoredStages(cache)) {
        const Blob original = ReadBlob(stage.file);
        const auto write = [&](u32 version) {
            Serialization::Archive ar;
            Serialization::Writer meta{ar};
            meta.Write(version);
            meta.Write(original.data() + 4, 4 + sizeof(u64)); // the version of the code, the permutation's hash
            meta.Write(stage.index);
            stage.spec.Serialize(ar);
            stage.info->Serialize(ar);
            return ar.TakeOff();
        };
        REQUIRE(write(stage.version) == original);
        for (auto& attribute : stage.spec.vs_attribs) {
            attribute.num_conversion = attribute.reserved[0] = attribute.reserved[1] = 0xAA;
        }
        WriteBlob(stage.file, write(7));
    }
    // Pixel shaders have no attributes: only the version differs.
    for (const auto& file : FilesOf(cache, ".meta")) {
        Blob bytes = ReadBlob(file);
        bytes[0] = 7;
        WriteBlob(file, std::move(bytes));
    }
}
bool Kept(const std::map<std::string, std::string>& before, const fs::path& cache) {
    const auto after = StoredFiles(fixture::Long(cache));
    return std::ranges::all_of(before, [&](const auto& file) { return after.contains(file.first) && after.at(file.first) == file.second; });
}
template <void (*run)(const Gpu&)> void OnBothInputs() {
    for (const Gpu& gpu : {kRx580, kRx6600}) {
        GuestMemory::Clear();
        run(gpu);
        NoMisuse();
    }
}
/// Draws in one session over `cache`; returns what it had to compile.
size_t PlaySession(const fs::path& cache, const Gpu& gpu, FormatScene& scene, const std::vector<GuestFormat>& formats, u32 set = 0) {
    StoredGame game(cache, gpu);
    DrawInTurn(game, scene, formats, set);
    return Compiled(game);
}

void EmptyStore(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    CHECK_IS(PlaySession(cache.path(), gpu, scene, kEveryConversion), kEveryConversion.size());
    CheckStoredStages(cache.path(), kEveryConversion.size());
}
void FirstSession(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    {
        StoredGame game(cache.path(), gpu);
        CHECK_IS(game.counts.total, 0);
        DrawInTurn(game, scene, {kUscaled16, kUint16});
    }
    CHECK_IS(StoredKeys(cache.path()), 2);
    CHECK_IS(FilesOf(cache.path(), ".meta").size(), 3); // two vertex shaders and one pixel shader
    CHECK_IS(FilesOf(cache.path(), ".spv").size(), 3);
}
void ExistingStore(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), gpu, scene, kEveryConversion);
    const auto files = StoredFiles(cache.path());
    CHECK_IS(PlaySession(cache.path(), gpu, scene, kEveryConversion, 1), 0);
    CHECK(StoredFiles(cache.path()) == files);
}
using FormatPairs = std::vector<std::pair<GuestFormat, GuestFormat>>;
const FormatPairs kOnceSharedPairs(std::begin(kOnceShared), std::end(kOnceShared));
/// A guest shader of its own for each pair of formats, all drawn in the same sessions.
struct PairScenes {
    explicit PairScenes(const FormatPairs& pairs_) : pairs(pairs_) {
        for (size_t i = 0; i < pairs.size(); ++i) {
            scenes.emplace_back(i + 1);
        }
    }
    /// `formats(one, other)` in turn for each pair.
    template <typename Formats> void Draw(StoredGame& game, const Formats& formats, u32 set = 0) {
        for (size_t i = 0; i < pairs.size(); ++i) {
            DrawInTurn(game, scenes[i], formats(pairs[i].first, pairs[i].second), set);
        }
    }
    template <typename Formats> size_t Play(const fs::path& cache, const Gpu& gpu, const Formats& formats, u32 set = 0) {
        StoredGame game(cache, gpu);
        Draw(game, formats, set);
        return Compiled(game);
    }
    FormatPairs pairs;
    std::deque<FormatScene> scenes;
};
std::vector<GuestFormat> OnlyOne(GuestFormat one, GuestFormat) { return {one}; }
std::vector<GuestFormat> OneOther(GuestFormat one, GuestFormat other) { return {one, other}; }
std::vector<GuestFormat> OtherOne(GuestFormat one, GuestFormat other) { return {other, one}; }
std::vector<GuestFormat> OtherOneOther(GuestFormat one, GuestFormat other) { return {other, one, other}; }

/// A store made with one format, then a session that needs the other.
void StoreMadeWith(const Gpu& gpu, const FormatPairs& pairs) {
    fixture::TempFolder cache;
    PairScenes scenes(pairs);
    CHECK_IS(scenes.Play(cache.path(), gpu, OnlyOne), pairs.size());
    const auto files = StoredFiles(cache.path());
    CHECK_IS(scenes.Play(cache.path(), gpu, OtherOne), pairs.size());
    CHECK(Kept(files, cache.path()));
    CHECK_IS(scenes.Play(cache.path(), gpu, OneOther, 1), 0);
    CheckStoredStages(cache.path(), 2 * pairs.size());
}
void StoreMadeWithFloat(const Gpu& gpu) { StoreMadeWith(gpu, {{kFloat8, kUscaled8}, {kFloats, kUscaled16}}); }
void StoreMadeWithUscaled(const Gpu& gpu) { StoreMadeWith(gpu, {{kUscaled8, kFloat8}, {kUscaled16, kFloats}}); }
void SessionWithOtherFormat(const Gpu& gpu) { StoreMadeWith(gpu, kOnceSharedPairs); }
void SessionWithEquivalentFormat(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), gpu, scene, {{k8x4, kUscaled}, {k8x4, kUnorm}});
    StoredGame game(cache.path(), gpu);
    DrawInTurn(game, scene, {kUscaled16, {k16x4, kFloat}});
    CHECK_IS(Compiled(game), gpu.dynamic_inputs ? 0 : 2); // static vertex inputs need the host format, never another shader
    CHECK_IS(StoredStages(cache.path()).size(), 2);
}
void OldAmbiguousEntry(const Gpu& gpu) {
    // Which of the two the stored shader was made for cannot be known: neither uses it, and nothing is deleted.
    fixture::TempFolder cache;
    PairScenes scenes(kOnceSharedPairs);
    const size_t count = kOnceSharedPairs.size();
    scenes.Play(cache.path(), gpu, OnlyOne);
    ToEarlierVersion(cache.path());
    const auto files = StoredFiles(cache.path());
    {
        StoredGame game(cache.path(), gpu);
        CHECK_IS(game.counts.loaded, 0);
        CHECK_IS(game.counts.rejected, count);
        scenes.Draw(game, OtherOneOther);
        CHECK_IS(PipelinesMade(), 2 * count);
    }
    CHECK(Kept(files, cache.path()));
    CHECK_IS(scenes.Play(cache.path(), gpu, OneOther, 1), 0); // made once, not in every session
}
void OldValidEntry(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    const std::vector<GuestFormat> formats{kFloats, {k8x4, kUnorm}, {k32x2, kFloat}, {k16x4, kSnorm}};
    PlaySession(cache.path(), gpu, scene, formats);
    ToEarlierVersion(cache.path());
    const auto files = StoredFiles(cache.path());
    const size_t compiled = PlaySession(cache.path(), gpu, scene, formats, 1);
    IS(compiled == 0, "an unambiguous entry of the earlier version is used");
    CHECK(StoredFiles(cache.path()) == files);
}
void IncompatibleMetadata(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), gpu, scene, {kUscaled16});
    const auto meta = StoredStages(cache.path()).at(0).file;
    const Blob original = ReadBlob(meta);
    const auto unusable = [&](const char* what, Blob bytes) {
        const About about(std::string("stored metadata: ") + what);
        WriteBlob(meta, std::move(bytes));
        StoredGame game(cache.path(), gpu);
        CHECK_IS(game.counts.loaded, 0);
        DrawInTurn(game, scene, {kUint16, kUscaled16});
    };
    for (const u8 version : {6, 9}) { // before and after the two this version reads
        Blob bytes = original;
        bytes[0] = version;
        unusable("another version", bytes);
        fs::remove_all(cache.path());
        PlaySession(cache.path(), gpu, scene, {kUscaled16});
    }
    Blob cut = original;
    cut.resize(cut.size() / 2);
    unusable("cut and sealed again", cut);
}
void IncompatibleBinary() {
    using namespace Vulkan::PipelineBinaryCache;
    const Key driver_key{1, 2, 3}, pipeline_key{4, 5};
    const std::vector<Binary> binaries{{{7}, {1, 2, 3, 4}}};
    const auto bytes = Encode(driver_key, pipeline_key, 13, binaries);
    CHECK(Decode(bytes, driver_key, pipeline_key, 13).has_value());
    CHECK(!Decode(bytes, Key{1, 2, 4}, pipeline_key, 13) && !Decode(bytes, driver_key, Key{4, 6}, 13) && !Decode(bytes, driver_key, pipeline_key, 14));
    for (size_t at = 0; at < bytes.size(); ++at) {
        auto damaged = bytes;
        damaged[at] ^= 0x10;
        CHECK(!Decode(damaged, driver_key, pipeline_key, 13));
    }
    // A stored pipeline whose vertex inputs are not those of its key.
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), kRx580, scene, {kUscaled16});
    const auto key = FilesOf(cache.path(), ".key").at(0);
    Blob stored = ReadBlob(key);
    stored[8 + offsetof(Vulkan::GraphicsPipelineKey, vertex_buffer_formats) + 4] ^= 1; // input 1 of the key alone
    WriteBlob(key, stored);
    StoredGame game(cache.path());
    CHECK_IS(game.counts.loaded, 0);
    DrawInTurn(game, scene, {kUscaled16, kUint16});
}
void PartlyDamagedStore(const Gpu& gpu) {
    fixture::TempFolder cache;
    std::deque<FormatScene> scenes;
    {
        StoredGame game(cache.path(), gpu);
        for (u64 id = 1; id <= 4; ++id) {
            DrawInTurn(game, scenes.emplace_back(id), {kUscaled16});
        }
    }
    const auto stages = StoredStages(cache.path());
    REQUIRE(stages.size() == 4);
    fs::resize_file(stages[0].file, fs::file_size(stages[0].file) / 2);
    const auto code = stages[1].file.parent_path() / fmt::format("{:#018x}_0.spv", stages[1].info->pgm_hash);
    std::string text = fixture::Read(code);
    text[text.size() / 2] ^= 1;
    fixture::Write(code, text);
    {
        StoredGame game(cache.path(), gpu);
        CHECK_IS(game.counts.loaded, 2); // the damage takes nothing else with it
        for (auto& scene : scenes) {
            DrawInTurn(game, scene, {kUscaled16, kUint16});
        }
    }
    StoredGame game(cache.path(), gpu);
    CHECK_IS(game.counts.loaded, 8);
}
void UnwritableEntries(const Gpu& gpu) {
    fixture::TempFolder model, cache;
    FormatScene scene;
    PlaySession(model.path(), gpu, scene, {kUscaled16, kUint16});
    for (const auto* extension : {".key", ".meta", ".spv"}) { // folders where the files should go
        for (const auto& file : FilesOf(model.path(), extension)) {
            fs::create_directories(cache.path() / "CUSA10602" / file.filename() / "in the way");
        }
    }
    CHECK_IS(PlaySession(cache.path(), gpu, scene, {kUscaled16, kUint16, kUscaled16}), 2);
    CHECK(FilesOf(cache.path(), ".tmp").empty());
    CHECK_IS(PlaySession(cache.path(), gpu, scene, {kUint16, kUscaled16}), 2);
}

/// `file` open as another program may have it: nobody else replaces or removes it, and with `alone` nobody reads it.
std::shared_ptr<void> HeldOpen(const fs::path& file, [[maybe_unused]] bool alone) {
#ifdef _WIN32
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, alone ? 0 : FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(handle != INVALID_HANDLE_VALUE);
    return {handle, CloseHandle};
#else
    return std::make_shared<std::ifstream>(file, std::ios::binary);
#endif
}
#ifdef _WIN32
std::chrono::milliseconds Shortest(const std::function<void()>& run) {
    auto shortest = std::chrono::milliseconds::max();
    for (u32 i = 0; i < 3; ++i) {
        const auto start = std::chrono::steady_clock::now();
        run();
        shortest = std::min(shortest, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start));
    }
    return shortest;
}
#endif
void OpenEntryReplaced() {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), kRx580, scene, {kUscaled16});
    const auto key = FilesOf(cache.path(), ".key").at(0);
    std::string damaged = fixture::Read(key);
    damaged[100] ^= 1;
    fixture::Write(key, damaged);
    auto held = HeldOpen(key, false);
    std::atomic<bool> ended{false};
    std::thread scanner([&] { // lets go once the renderer has the new file beside the old one
        while (!ended && FilesOf(cache.path(), ".tmp").empty()) {
            std::this_thread::yield();
        }
        held.reset();
    });
    {
        StoredGame game(cache.path());
        CHECK_IS(game.counts.loaded, 0);
        DrawInTurn(game, scene, {kUscaled16});
    }
    ended = true;
    scanner.join();
    CHECK(FilesOf(cache.path(), ".tmp").empty());
    CHECK_IS(PlaySession(cache.path(), kRx580, scene, {kUscaled16}), 0);
}
void DrawingNeverWaitsForAFile() {
    // The thread that draws may be the one that saves a pipeline's binary: a held file costs it the entry, not the time.
    const fixture::TempFolder folder;
    const auto file = PipelineCacheFiles::LongPath(folder.path() / "pipeline.bin");
    const Blob before(500, 1), after(700, 2);
    Blob read;
    REQUIRE(Vulkan::PipelineBinaryCache::Save(file, before));
#ifdef _WIN32
    {
        const auto held = HeldOpen(file, false);
        CHECK(Shortest([&] { CHECK(!Vulkan::PipelineBinaryCache::Save(file, after)); }) < std::chrono::milliseconds(255));
        CHECK(Shortest([&] { CHECK(PipelineCacheFiles::WriteFileAtomically(file, after).value() == ERROR_SHARING_VIOLATION); }) >= std::chrono::milliseconds(255));
        CHECK(!PipelineCacheFiles::ReadWholeFile(file, read) && read == before);
    }
#endif
    CHECK(Vulkan::PipelineBinaryCache::Save(file, after));
    CHECK(!PipelineCacheFiles::ReadWholeFile(file, read) && read == after);
    CHECK_IS(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()), 1);
}
void OpenFiles() {
    OpenEntryReplaced();
    DrawingNeverWaitsForAFile();
}
/// The profile cannot be read for one session; `after` sees the store that session leaves.
void WithoutProfile(const std::function<void(const fs::path& cache, FormatScene& scene, const std::map<std::string, std::string>& files)>& after) {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), kRx580, scene, {kUscaled16, kUint16});
    const auto files = StoredFiles(cache.path());
    const auto profile = cache.path() / "CUSA10602" / "profile.bin";
    {
#ifdef _WIN32
        const auto held = HeldOpen(profile, true);
#else
        fs::rename(profile, cache.path() / "aside");
        fs::create_directory(profile); // it is there and cannot be read, whoever runs this
#endif
        StoredGame game(cache.path());
        CHECK_IS(game.counts.total, 0);
        DrawInTurn(game, scene, {kUint16, kUscaled16, kFloats});
    }
#ifndef _WIN32
    fs::remove(profile);
    fs::rename(cache.path() / "aside", profile);
#endif
    after(cache.path(), scene, files);
}
void LockedProfile() {
    WithoutProfile([](const fs::path& cache, FormatScene&, const auto& files) { CHECK(StoredFiles(cache) == files); });
}
void RecoveredWithoutLoss() {
    WithoutProfile([](const fs::path& cache, FormatScene& scene, const auto& files) {
        CHECK_IS(PlaySession(cache, kRx580, scene, {kUscaled16, kUint16}), 0);
        CHECK(StoredFiles(cache) == files);
        CHECK_IS(PlaySession(cache, kRx580, scene, {kFloats, kUscaled16}), 1);
        CHECK(Kept(files, cache));
    });
}
void InvalidationInScope(const Gpu& gpu) {
    // Of an earlier version's store only the shaders that cannot be told apart are made again.
    fixture::TempFolder cache;
    FormatScene clear(1), ambiguous(2);
    {
        StoredGame game(cache.path(), gpu);
        DrawInTurn(game, clear, {kFloats});
        DrawInTurn(game, ambiguous, {kUint16, kFloats});
    }
    ToEarlierVersion(cache.path());
    const auto files = StoredFiles(cache.path());
    {
        StoredGame game(cache.path(), gpu);
        CHECK_IS(game.counts.loaded, 2);
        CHECK_IS(game.counts.rejected, 1);
        DrawInTurn(game, clear, {kFloats});
        DrawInTurn(game, ambiguous, {kFloats});
        CHECK_IS(Compiled(game), 0);
        DrawInTurn(game, ambiguous, {kUscaled16, kUint16});
        CHECK_IS(Compiled(game), 2);
    }
    CHECK(Kept(files, cache.path()));
}
void InFolder(const fs::path& path) {
    const fs::path folder = fixture::Long(path);
    fs::create_directories(folder);
    FormatScene scene;
    CHECK_IS(PlaySession(folder, kRx580, scene, {kUscaled16, kUint16}), 2);
    CheckStoredStages(folder, 2);
    CHECK_IS(PlaySession(folder, kRx580, scene, {kUint16, kUscaled16}, 1), 0);
}
void LongFolder() {
    const fixture::TempFolder root;
    fs::path folder = root.path();
    while (folder.native().size() < 300) {
        folder /= "a folder with a long name";
    }
    InFolder(folder);
}
void UnicodeFolder() {
    const fixture::TempFolder root;
    InFolder(root.path() / fs::path(u8"十三機兵 防衛圏") / fs::path(u8"кэш é ß"));
}
void TwoSessions(const Gpu& gpu) {
    fixture::TempFolder cache;
    FormatScene scene;
    CHECK_IS(PlaySession(cache.path(), gpu, scene, {kFloats, kUscaled16, kUint16}), 3);
    CHECK_IS(PlaySession(cache.path(), gpu, scene, {kUint16, kFloats, kUscaled16}, 1), 0);
    CheckStoredStages(cache.path(), 3);
}
void ThreeSessions(const Gpu& gpu) {
    fixture::TempFolder cache;
    PairScenes scenes({{kFloat8, kUscaled8}, {kSint16, kSscaled16}});
    CHECK_IS(scenes.Play(cache.path(), gpu, OnlyOne), 2);
    CHECK_IS(scenes.Play(cache.path(), gpu, [](GuestFormat, GuestFormat other) { return std::vector{other}; }), 2);
    CHECK_IS(scenes.Play(cache.path(), gpu, [](GuestFormat one, GuestFormat other) { return std::vector{one, other, one}; }, 1), 0);
    CheckStoredStages(cache.path(), 4);
}

// ------------------------------------------------------------- concurrency ---

bool IsVertexCode(std::span<const u32> code) {
    for (size_t at = 5; at < code.size(); at += std::max(1u, code[at] >> 16)) {
        if ((code[at] & 0xFFFF) == u32(spv::Op::OpEntryPoint)) {
            return code[at + 1] == u32(spv::ExecutionModel::Vertex);
        }
    }
    return false;
}
/// The game rewrites input 1 once, after the renderer has translated the shader and before it files it.
void ChangeDuringCompile(Scene& scene, const AmdGpu::Buffer& sharp) {
    driver.on_module = [&scene, sharp, done = false](std::span<const u32> code) mutable {
        if (!done && IsVertexCode(code)) {
            done = true;
            scene.table[1] = sharp;
        }
    };
}
/// Draws `scene` with `before` while it becomes `after`.
template <typename Game> void DrawWhileChanging(Game& game, FormatScene& scene, GuestFormat before, GuestFormat after) {
    scene.Use(before);
    ChangeDuringCompile(scene, StreamOf(after, Samples(after)));
    CHECK_IS(game.Draw(scene).size(), 1);
    driver.on_module = nullptr;
}
void ChangedDuringCompile(const FormatPairs& pairs) {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        fixture::TempFolder cache;
        PairScenes scenes(pairs);
        {
            StoredGame game(cache.path(), gpu);
            for (size_t i = 0; i < pairs.size(); ++i) {
                const auto [before, after] = pairs[i];
                DrawWhileChanging(game, scenes.scenes[i], before, after);
                DrawInTurn(game, scenes.scenes[i], {after, before, after, before});
            }
        }
        CheckStoredStages(cache.path(), 2 * pairs.size());
        CHECK_IS(scenes.Play(cache.path(), gpu, OneOther, 1), 0);
        NoMisuse();
    }
}
void DescriptorChangedDuringCompile() {
    ChangedDuringCompile({{kUint16, kFloats}});
    for (const Gpu& gpu : {kRx6600, kRx580}) { // and one that becomes impossible
        GuestMemory::Clear();
        VulkanGame game(gpu);
        FormatScene scene;
        scene.Use(kUscaled16);
        ChangeDuringCompile(scene, Broken(scene.table[1]));
        CHECK_IS(game.Draw(scene).size(), 1);
        driver.on_module = nullptr;
        DrawInTurn(game, scene, {kUscaled16, kUint16});
        NoMisuse();
    }
}
void FloatToUscaledDuringCompile() { ChangedDuringCompile({{kFloats, kUscaled16}, {kFloat8, kUscaled8}}); }
void UscaledToFloatDuringCompile() { ChangedDuringCompile({{kUscaled16, kFloats}, {kUscaled8, kFloat8}}); }
void CapturedBeforeTheChange() {
    // The shader is filed under the descriptor it was translated from, whatever the table says by then.
    fixture::TempFolder cache;
    PairScenes scenes(kOnceSharedPairs);
    std::map<u64, u32> conversions; // by guest shader
    {
        StoredGame game(cache.path(), kRx6600);
        for (size_t i = 0; i < scenes.pairs.size(); ++i) {
            const auto [one, other] = scenes.pairs[i];
            DrawWhileChanging(game, scenes.scenes[i], one, other);
            conversions[0x5CE0001 + i] = u32(Vsharp(one.data, one.number).GetNumberConversion());
        }
    }
    CheckStoredStages(cache.path(), scenes.pairs.size());
    for (const auto& stage : StoredStages(cache.path())) {
        CHECK_IS(stage.spec.vs_attribs.at(1).num_conversion, conversions.at(stage.info->pgm_hash));
    }
}
/// Each thread compiles its scene's shader at once with the others, several times over.
void CompileTogether(const std::vector<GuestFormat>& formats) {
    std::deque<FormatScene> scenes;
    std::vector<std::vector<u32>> alone;
    for (const auto format : formats) {
        scenes.emplace_back().table[1] = StreamOf(format, Samples(format));
        alone.push_back(Stage(scenes.back()).Compile());
    }
    std::barrier together{std::ptrdiff_t(formats.size())};
    std::atomic<u32> right{0};
    std::vector<std::thread> threads;
    constexpr u32 kRounds = 10;
    for (size_t i = 0; i < formats.size(); ++i) {
        threads.emplace_back([&, i] {
            for (u32 round = 0; round < kRounds; ++round) {
                Stage stage(scenes[i]);
                together.arrive_and_wait();
                const auto code = stage.Compile();
                right += code == alone[i] && OperationsOf(code) == OperationsFor(formats[i]) &&
                         stage.Specialize().vs_attribs.at(1).num_conversion == u8(Vsharp(formats[i].data, formats[i].number).GetNumberConversion());
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    CHECK_IS(right, kRounds * formats.size());
}
void DistinctInParallel() { CompileTogether(kEveryConversion); }
void EquivalentInParallel() {
    CompileTogether(std::vector<GuestFormat>(6, kUscaled16));
    // The background warm-up builds one shader's pipelines on several threads.
    fixture::TempFolder cache;
    FormatScene scene;
    const std::vector<GuestFormat> formats{{k8x4, kUscaled}, kUscaled16, {k2_10_10_10, kUscaled}, kFloats, {k8x4, kUnorm}, {k16x4, kFloat}};
    PlaySession(cache.path(), kRx580, scene, formats);
    for (u32 round = 0; round < 5; ++round) {
        StoredGame game(cache.path());
        CHECK_IS(game.counts.loaded, formats.size());
        CHECK_IS(Different(DrawInTurn(game, scene, formats)), 2);
        CHECK_IS(Compiled(game), 0);
    }
}
/// Another thread rewrites input 1 with one format or the other for as long as `run` lasts. Its V#s are of one size, so
/// that a torn one is still one of the two.
void WhileRewritten(FormatScene& scene, GuestFormat one, GuestFormat other, const std::function<void()>& run) {
    REQUIRE(ElementBytes(one) == ElementBytes(other));
    const u8* data = Samples(one);
    const std::array sharps{StreamOf(one, data), StreamOf(other, data)};
    scene.table[1] = sharps[0];
    std::atomic<bool> stop{false};
    std::thread guest_thread([&] {
        for (u32 i = 0; !stop; ++i) {
            std::atomic_ref<u64>(reinterpret_cast<u64*>(&scene.table[1])[1]).store(reinterpret_cast<const u64*>(&sharps[i % 2])[1]);
        }
    });
    run();
    stop = true;
    guest_thread.join();
}
void FiledUnderItsKey() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        fixture::TempFolder cache;
        std::deque<FormatScene> scenes;
        {
            StoredGame game(cache.path(), gpu);
            for (u64 id = 1; id <= 20; ++id) { // a new guest shader each time, compiled while its table changes
                auto& scene = scenes.emplace_back(id);
                WhileRewritten(scene, kUint16, kUscaled16, [&] { CHECK_IS(game.Draw(scene).size(), 1); });
                DrawInTurn(game, scene, {kUscaled16, kUint16});
            }
        }
        CheckStoredStages(cache.path(), 40);
        NoMisuse();
    }
}
void NothingLeftOver() {
    fixture::TempFolder cache;
    FormatScene scene;
    {
        StoredGame game(cache.path());
        WhileRewritten(scene, kSint16, kSscaled16, [&] {
            for (u32 i = 0; i < 100; ++i) {
                game.Draw(scene);
            }
        });
        CHECK(PipelinesMade() <= 2);
        DrawInTurn(game, scene, {kSint16, kSscaled16});
        CHECK_IS(PipelinesMade(), 2);
    }
    { // OpenGL searches and compiles by itself
        GlGame game(false);
        FormatScene drawn;
        WhileRewritten(drawn, kSint16, kSscaled16, [&] {
            for (u32 i = 0; i < 100; ++i) {
                game.Draw(drawn);
            }
        });
        CHECK(gl_driver.programs.size() <= 2);
        CHECK_IS(Different(DrawInTurn(game, drawn, {kSint16, kSscaled16})), 2);
        CHECK_IS(gl_driver.programs.size(), 2);
    }
    CheckStoredStages(cache.path(), 2);
    CHECK_IS(StoredKeys(cache.path()), 2);
    CHECK(FilesOf(cache.path(), ".tmp").empty());
    CHECK_IS(PlaySession(cache.path(), kRx580, scene, {kSscaled16, kSint16}), 0);
}
void NoDeadlockBetweenFormats() {
    VulkanGame game;
    game.Prepare(2);
    FormatScene scene;
    u32 drawn = 0;
    WhileRewritten(scene, kUint16, kUscaled16, [&] {
        for (u32 frame = 0; frame < 200; ++frame) {
            CommandBuffer commands;
            commands.Draw(scene);
            game.Submit(commands);
            if (frame % 20 == 19) {
                game.Finish();
                drawn += u32(game.Drawn().size());
            }
        }
    });
    CHECK_IS(drawn, 200);
    DrawInTurn(game, scene, kEveryConversion);
    NoMisuse();
}
void EndWithPendingCompiles() {
    fixture::TempFolder cache;
    std::deque<FormatScene> scenes;
    for (u32 round = 0; round < 4; ++round) {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path()); // the warm-up of the round before still runs
        for (u32 i = 0; i < 6; ++i) {
            auto& scene = scenes.emplace_back(scenes.size() + 1);
            scene.Use(kEveryConversion[scenes.size() % kEveryConversion.size()]);
            CommandBuffer commands;
            commands.Draw(scene);
            game.Submit(commands);
        }
    }
    CHECK_IS(Storage::DataBase::Instance().PendingRequests(), 0);
    CHECK(FilesOf(cache.path(), ".tmp").empty());
    const size_t stored = StoredStages(cache.path()).size(); // all of them unless the disk took longer than the end waits
    CHECK(stored <= scenes.size());
    CheckStoredStages(cache.path(), stored);
    StoredGame game(cache.path());
    CHECK(game.counts.loaded <= stored);
    for (size_t i = 0; i < scenes.size(); ++i) {
        DrawInTurn(game, scenes[i], {kEveryConversion[(i + 1) % kEveryConversion.size()]});
    }
    CHECK_IS(PipelinesMade(), scenes.size());
    NoMisuse();
}

// ------------------------------------------- builds, GPUs and what it costs ---

void OnBuilds(const std::vector<Build>& builds) {
    fixture::TempFolder cache; // one for all, with a folder for each title
    for (const auto& [serial, version] : builds) {
        const About about(fmt::format("build: {} {}", serial, version));
        GuestMemory::Clear();
        FormatScene scene;
        {
            StoredGame game(cache.path(), kRx580, serial, version);
            DrawInTurn(game, scene, {kFloat8, kUscaled8, kUint16, kUscaled16, kFloats, kSscaled16});
        }
        StoredGame game(cache.path(), kRx6600, serial, version);
        DrawInTurn(game, scene, {kUscaled8, kFloat8, kUscaled16, kUint16});
        CHECK(Common::ElfInfo::Instance().GameSerial() == serial);
        NoMisuse();
    }
}
void NineBuilds() {
    OnBuilds({{"CUSA19610", "01.00"}, {"CUSA19610", "01.01"}, {"CUSA19610", "01.02"}, {"CUSA19620", "01.00"}, {"CUSA19620", "01.01"},
              {"CUSA10602", "01.00"}, {"CUSA10602", "01.03"}, {"CUSA10602", "01.04"}, {"CUSA18093", "01.00"}});
}
void OtherPackagings() {
    // A canonical or repackaged executable runs as its build, with the store of its title: another version of the title, or
    // the Asian edition's own name for its version, finds the shaders of the first and compiles none.
    fixture::TempFolder cache;
    for (const auto& [serial, first, second] : {std::array{"CUSA18093", "01.00", "01.01"}, std::array{"CUSA19620", "01.00", "01.01"},
                                                std::array{"CUSA19610", "01.00", "01.02"}, std::array{"CUSA10602", "01.00", "01.04"}}) {
        const About about(fmt::format("title: {}", serial));
        GuestMemory::Clear();
        FormatScene scene;
        {
            StoredGame game(cache.path(), kRx580, serial, first);
            DrawInTurn(game, scene, {kFloat8, kUscaled8, kUint16, kUscaled16});
        }
        StoredGame game(cache.path(), kRx580, serial, second);
        DrawInTurn(game, scene, {kUscaled16, kUscaled8, kUint16, kFloat8}, 1);
        CHECK_IS(Compiled(game), 0);
        NoMisuse();
    }
}
void FormatsOn(const Gpu& gpu) {
    GuestMemory::Clear();
    fixture::TempFolder cache;
    FormatScene scene;
    CHECK_IS(PlaySession(cache.path(), gpu, scene, kEveryConversion), kEveryConversion.size());
    CHECK_IS(PlaySession(cache.path(), gpu, scene, kEveryConversion, 1), 0);
    NoMisuse();
}
template <const Gpu&... gpus> void FormatsOnGpus() { (FormatsOn(gpus), ...); }
constexpr char kCompiledOnce[] = "equal code is compiled once";
void NoNeedlessVariants() {
    // Every format in two orders: as many shaders as there are pieces of code, and none more the second time.
    const auto formats = EveryVertexFormat();
    VulkanGame game;
    FormatScene scene;
    std::map<u64, std::set<u64>> pipelines; // of each piece of code
    for (const u32 round : {0u, 1u}) {
        for (size_t i = 0; i < formats.size(); ++i) {
            scene.Use(formats[round ? formats.size() - 1 - i : i]);
            const auto draw = game.Draw(scene).at(0);
            pipelines[draw.vertex_module].insert(draw.pipeline);
        }
    }
    IS(std::ranges::all_of(pipelines, [](const auto& code) { return code.second.size() == 1; }), kCompiledOnce);
    IS(PipelinesMade() == pipelines.size(), fmt::format("{}: {} pipelines for {} pieces of code", kCompiledOnce, PipelinesMade(), pipelines.size()));
    std::printf("  %zu vertex formats, %zu shaders\n", formats.size(), pipelines.size());
}
void CostOfTheConversion() {
    FormatScene scene(1, 4);
    for (u32 i = 0; i < 4; ++i) {
        scene.table[i] = StreamOf(kEveryConversion[i], scene.positions);
    }
    const Stage stage(scene);
    constexpr u32 kTimes = 20'000;
    const auto nanoseconds = [](const auto& run) {
        double best = 1e9;
        for (u32 round = 0; round < 7; ++round) {
            const auto start = std::chrono::steady_clock::now();
            for (u32 i = 0; i < kTimes; ++i) {
                run();
            }
            best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / kTimes);
        }
        return best;
    };
    u64 sum = 0;
    const double whole = nanoseconds([&] { sum += stage.Specialize().vs_attribs.size(); });
    const double conversions = nanoseconds([&] {
        for (u32 i = 0; i < 4; ++i) {
            sum += u32(const_cast<const volatile AmdGpu::Buffer*>(scene.table) != nullptr) + u32(scene.table[i].GetNumberConversion());
            std::atomic_signal_fence(std::memory_order_seq_cst);
        }
    });
    const auto one = stage.Specialize(), other = stage.Specialize();
    const double equal = nanoseconds([&] { sum += one == other; });
    CHECK(sum > 0);
    CHECK(conversions < whole / 2);
    std::printf("  a specialization of 4 inputs: %.0f ns, of which their conversions %.1f ns; comparing two: %.1f ns\n", whole, conversions, equal);
}

// ---------------------------------------- the same in a process of its own ---

void ChildFormats(const std::vector<GuestFormat>& formats, const Gpu& gpu = kRx6600) {
    VulkanGame game(gpu);
    FormatScene scene;
    DrawInTurn(game, scene, formats);
}
void ChildFiled() {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), kRx6600, scene, {kUint16});
    CheckStoredStages(cache.path(), 1);
}
void ChildSwizzles() {
    VulkanGame game;
    FormatScene scene;
    DrawSelected(game, scene, kFloats, {4, 5, 6, 7});
    DrawSelected(game, scene, kFloats, {7, 6, 5, 4});
}
constexpr char kReused[] = "an equal descriptor has its pipeline already";
void ChildReuse() {
    VulkanGame game;
    FormatScene scene;
    const u8* data = scene.Use(kUscaled16);
    for (u32 i = 0; i < 5; ++i) {
        CheckNumbers(game.Draw(scene).at(0), 1, kUscaled16, data);
    }
    IS(PipelinesMade() == 1, kReused);
}
constexpr char kMoved[] = "another address needs no other shader";
void ChildMoved() {
    VulkanGame game;
    FormatScene scene;
    DrawInTurn(game, scene, {kUscaled16, kUscaled16, kUscaled16});
    IS(PipelinesMade() == 1, kMoved);
}
void ChildOldStore(GuestFormat stored, GuestFormat drawn, size_t compiled) {
    fixture::TempFolder cache;
    FormatScene scene;
    PlaySession(cache.path(), kRx6600, scene, {stored});
    ToEarlierVersion(cache.path());
    const size_t made = PlaySession(cache.path(), kRx6600, scene, {drawn});
    IS(made == compiled, "an unambiguous entry of the earlier version is used");
}
void ChildChangedDuringCompile() {
    VulkanGame game;
    FormatScene scene;
    scene.Use(kFloats);
    ChangeDuringCompile(scene, StreamOf(kUscaled16, Samples(kUscaled16)));
    game.Draw(scene);
    DrawInTurn(game, scene, {kUscaled16, kFloats});
}
constexpr std::pair<std::string_view, void (*)()> kFormatChildren[] = {
    {"unsigned", [] { ChildFormats({kFloat8, kUscaled8, kUint16, kUscaled16}); }},
    {"signed", [] { ChildFormats({kSint16, kSscaled16, kSnormNz16, kSnormNz8}); }},
    {"unorm32-gl",
     [] {
         GlGame game(false);
         FormatScene scene;
         DrawInTurn(game, scene, {{k32x4, kUint}, kUnorm32});
     }},
    {"float-uscaled", [] { ChildFormats({kFloats, kUscaled16}); }},
    {"uscaled-float", [] { ChildFormats({kUscaled16, kFloats}); }},
    {"uscaled", [] { ChildFormats({kUscaled16}); }},
    {"sscaled", [] { ChildFormats({kSscaled16}); }},
    {"filed", ChildFiled},
    {"host-formats", [] { ChildFormats({{k8x4, kUnorm}, {k8x4, kSnorm}, {k16x4, kFloat}}, kRx580); }},
    {"swizzles", ChildSwizzles},
    {"reuse", ChildReuse},
    {"moved", ChildMoved},
    {"old-ambiguous", [] { ChildOldStore(kUscaled16, kUint16, 1); }},
    {"old-clear", [] { ChildOldStore(kFloats, kFloats, 0); }},
    {"permutations", [] { ChildFormats({kUint16, kUscaled16, kUint16}); }},
    {"changed", ChildChangedDuringCompile},
    {"parity", [] { SameOnEveryBackend({kUint16, kUscaled16}); }},
    {"variants", NoNeedlessVariants},
    {"isolation", [] { VulkanGame game; }},
};
void (*FormatChild(std::string_view what))() {
    const auto child = std::ranges::find(kFormatChildren, what, &std::pair<std::string_view, void (*)()>::first);
    return child == std::end(kFormatChildren) ? nullptr : child->second;
}

// --------------------------------------------------------- the counterproofs ---

constexpr char kStoredRight[] = "a stored shader converts as its specialization says";
void SharingReturns() { Counterproof(311, "unsigned", 1, kNumbersRight); }
void ConversionLeftOut() { Counterproof(312, "signed", 1, kNumbersRight); }
void OnlyTheClass() { Counterproof(313, "unorm32-gl", 1, kNumbersRight); }
void FloatShaderForUscaled() { Counterproof(314, "float-uscaled", 1, "location 1 is read as f and its format is u"); }
void UscaledShaderForFloat() { Counterproof(315, "uscaled-float", 1, "location 1 is read as u and its format is f"); }
void UscaledAsUnorm() { Counterproof(316, "uscaled", 1, kNumbersRight); }
void SscaledAsSnorm() { Counterproof(317, "sscaled", 1, kNumbersRight); }
void SignIgnored() { Counterproof(318, "sscaled", 1, kNumbersRight); }
void WrongOperation() { Counterproof(319, "sscaled", 1, kNumbersRight); }
void FiledUnderAnotherKey() {
    Counterproof(320, "filed", 1, kStoredRight);
    Counterproof(320, "unsigned", 1, kNumbersRight);
}
void FieldLeftOutOfEquality() { Counterproof(321, "host-formats", 1, kNumbersRight); }
void FieldLeftOutOfSpecialization() { Counterproof(322, "swizzles", 1, kNumbersRight); }
void PaddingInTheIdentity() { Counterproof(323, "reuse", 1, kReused); }
void AddressInTheIdentity() { Counterproof(324, "moved", 1, kMoved); }
void OldMetadataTrusted() { Counterproof(325, "old-ambiguous", 1, kNumbersRight); }
void PipelineOfAnotherPermutation() { Counterproof(326, "permutations", 1, kNumbersRight); }
void WholeStoreInvalidated() { Counterproof(327, "old-clear", 1, "an unambiguous entry of the earlier version is used"); }
void ReadTwice() { Counterproof(328, "changed", 1, kNumbersRight); }
void BackendsDiffer() { Counterproof(329, "parity", 1, kSameNumbers); }
void NeedlessVariants() { Counterproof(330, "variants", 1, kCompiledOnce); }
#ifndef _WIN32
int FindLibrary(dl_phdr_info* info, size_t, void* found) {
    for (const char* name : {"libvulkan_", "libGL", "libEGL", "_dri", "libgallium", "radeonsi", "nvidia", "libd3d12", "libdxcore"}) {
        if (info->dlpi_name && std::strstr(info->dlpi_name, name)) {
            *static_cast<std::string*>(found) += std::string(name) + " ";
        }
    }
    return 0;
}
#endif
/// The graphics drivers of this computer that this process has loaded. On Linux the program is linked against
/// the Vulkan loader itself, which loads a driver only when it is called.
std::string LoadedGraphics() {
    std::string found;
#ifdef _WIN32
    for (const char* name : {"vulkan-1.dll", "opengl32.dll", "d3d11.dll", "libEGL.dll", "libGLESv2.dll", "nvoglv64.dll", "amdvlk64.dll", "igvk64.dll"}) {
        if (GetModuleHandleA(name)) {
            found += std::string(name) + " ";
        }
    }
#else
    dl_iterate_phdr(FindLibrary, &found);
#endif
    return found;
}
void RealDriverRefused() {
    Counterproof(331, "isolation", kRealDriver, "isolation: refused to start Vulkan without the simulated driver");
    ChildFormats({kFloats, kUscaled16});
    const std::string loaded = LoadedGraphics();
    IS(loaded.empty(), "no graphics library of this computer is loaded: " + loaded);
}
