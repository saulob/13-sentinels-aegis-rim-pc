// Every vertex, pixel and compute shader of the nine builds, each different one translated once: by the recompiler as it is and
// as it was before the corrections of report 13S-MQVR5U. The work is done by child processes of the same program, so that a
// shader made-up descriptors cannot satisfy ends its child and not the test.
#pragma once

#include <atomic>
#include <cinttypes>
#include <span>
#include <sstream>
#include <thread>
#include <unordered_map>

#include "bugreports06_shapes.h"

#include "shader_recompiler/backend/bindings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"

namespace Shader {
IR::Program TranslateProgramBefore(const std::span<const u32>& code, Pools& pools, Info& info, RuntimeInfo& runtime_info, const Profile& profile);
}

namespace lab06 {

// ------------------------------------------------------------- the shaders ---

enum Kind : u32 { Pixel = 0, Vertex = 1, Compute = 4 };
using Slot = std::array<u8, 4>; ///< what a register holds: kind, semantic, register, flags

struct CorpusShader {
    u32 kind = 0, hash = 0;
    std::vector<u32> code;
    std::vector<Slot> slots;
    bool loops = false;
    bool operator==(const CorpusShader&) const = default;
};

inline std::vector<CorpusShader> AllIn(const std::string& image) {
    std::vector<CorpusShader> found;
    for (size_t at = image.find("OrbShdr"); at != std::string::npos; at = image.find("OrbShdr", at + 1)) {
        AmdGpu::BinaryInfo about;
        if (at + sizeof(about) > image.size()) break;
        std::memcpy(&about, image.data() + at, sizeof(about));
        for (size_t back = 8; back < 0x10000 && back <= at; back += 4) {
            std::array<u32, 2> words;
            std::memcpy(words.data(), image.data() + at - back, sizeof(words));
            if (words[0] != 0xBEEB03FF || size_t(words[1] + 1) * 8 != back) continue;
            CorpusShader shader{.kind = about.type, .hash = u32(about.shader_hash), .code = std::vector<u32>(about.length / 4), .slots = std::vector<Slot>(about.num_input_usage_slots)};
            std::memcpy(shader.code.data(), image.data() + at - back, shader.code.size() * 4);
            const size_t slots = at - about.chunk_usage_base_offset_in_dw * 4u - shader.slots.size() * 4;
            if (!shader.slots.empty()) std::memcpy(shader.slots.data(), image.data() + slots, shader.slots.size() * 4);
            shader.loops = std::ranges::any_of(shader.code, [](u32 word) { return word >= 0xBF820000 && word < 0xBF8A0000 && s16(word) < 0; });
            found.push_back(std::move(shader));
            break;
        }
    }
    return found;
}
/// What tells two shaders apart, whatever name they go by.
inline std::string ContentOf(const CorpusShader& shader) {
    std::string out(reinterpret_cast<const char*>(shader.code.data()), shader.code.size() * 4);
    out.append(reinterpret_cast<const char*>(shader.slots.data()), shader.slots.size() * 4);
    return out + char(shader.kind);
}

struct Entry {
    u32 hash;
    size_t shader; ///< in Corpus::shaders
};
struct Corpus {
    std::vector<CorpusShader> shaders; ///< each different one once
    std::array<std::vector<Entry>, kBuilds.size()> builds;
};
/// One image in memory at a time. Empty when an image is not here.
inline Corpus ReadCorpus() {
    Corpus corpus;
    std::unordered_map<std::string, size_t> known;
    for (size_t i = 0; i < kBuilds.size(); ++i) {
        for (auto& shader : AllIn(ReadImage(kBuilds[i].key))) {
            const auto [at, added] = known.try_emplace(ContentOf(shader), corpus.shaders.size());
            corpus.builds[i].push_back({shader.hash, at->second});
            if (added) corpus.shaders.push_back(std::move(shader));
        }
        if (corpus.builds[i].empty()) return {};
    }
    return corpus;
}

// ------------------------------------------------------------- translating one ---

/// The user data a shader's own table of inputs asks for, over made-up descriptors.
class GuestInputs {
public:
    explicit GuestInputs(const CorpusShader& shader) : extended_(512), sharps_(512) {
        const auto usual = Descriptors();
        for (size_t at = 0; at < sharps_.size(); at += 4) std::memcpy(&sharps_[at], &usual[12], 16);
        pictures_.resize(512);
        for (size_t at = 0; at < pictures_.size(); at += 8) std::memcpy(&pictures_[at], usual.data(), 32);
        for (u32 i = 0; i < 8; ++i) { // s_load_dwordx4 and buffer_load_format_xyzw for v4, v8...
            fetch_.insert(fetch_.end(), {0xC0000000 | 2 << 22 | 8 << 15 | 1 << 9 | 1 << 8 | i * 4, 0xBF8C0000, 0xE0000000 | 3 << 18 | 1 << 13, 128u << 24 | 2 << 16 | (4 + i * 4) << 8});
        }
        fetch_.insert(fetch_.end(), {0xBF8C0000, 0xBE802000, 0, 0});
        for (const auto& [kind, semantic, start, flags] : shader.slots) {
            u32* const to = start < 16 ? &user[start] : &extended_[start - 16u];
            switch (kind) {
            case 0: case 4: std::memcpy(to, flags & 2 ? usual.data() : &usual[12], flags & 2 && flags & 1 ? 32 : 16); break;
            case 1: std::memset(to, 0, 16); break;
            case 2: std::memcpy(to, &usual[12], 16); break;
            case 18: Point(to, fetch_); break;
            case 19: case 20: Point(to, pictures_); break;
            case 21: case 23: Point(to, sharps_); break;
            case 27: Point(to, extended_); break;
            default: throw std::runtime_error("an input of unknown kind " + std::to_string(kind));
            }
        }
    }
    GuestInputs(const GuestInputs&) = delete;

    UserData user{};

private:
    static void Point(u32* to, const std::vector<u32>& at) {
        const u32* const address = at.data();
        std::memcpy(to, &address, sizeof(address));
    }
    std::vector<u32> extended_, sharps_, pictures_, fetch_;
};

inline Shader::Profile UsualProfile() {
    Shader::Profile profile{};
    profile.max_viewport_width = profile.max_viewport_height = 16384;
    profile.subgroup_size = 64;
    return profile;
}

enum class Recompiler { Now, Before };

/// A shader translated once, kept with all its program points to.
class Translation {
public:
    Translation(const CorpusShader& shader, const UserData& user, Recompiler which)
        : code_(shader.code), user_(user), profile_(UsualProfile()), runtime_(RuntimeFor(shader)), info_(MakeInfo(shader)),
          program_((which == Recompiler::Now ? Shader::TranslateProgram : Shader::TranslateProgramBefore)(code_, pools_, info_, runtime_, profile_)) {}
    Translation(const Translation&) = delete;

    const Shader::IR::Program& Program() const { return program_; }
    Shader::Backend::GLSL::Stage Glsl(Target target) { return Shader::Backend::GLSL::EmitGLSL(profile_, runtime_, program_, target); }
    std::vector<u32> Spirv() {
        Shader::Backend::Bindings binding{};
        return Shader::Backend::SPIRV::EmitSPIRV(profile_, runtime_, program_, binding);
    }

private:
    static Shader::RuntimeInfo RuntimeFor(const CorpusShader& shader) {
        if (shader.kind == Pixel) return FragmentRuntime(shader.code, {.number = AmdGpu::NumberFormat::Unorm});
        Shader::RuntimeInfo runtime{};
        if (shader.kind == Vertex) {
            runtime.Initialize(Shader::HwStage::Vertex, Shader::SwStage::Vertex);
            runtime.props.num_input_vgprs = 3;
        } else {
            runtime.Initialize(Shader::HwStage::Compute, Shader::SwStage::Compute);
            runtime.hw.cs.workgroup_size = {8, 8, 1};
            runtime.hw.cs.tgid_enable = {true, true, true};
            runtime.hw.cs.shared_memory_size = 0x4000;
        }
        runtime.props.num_user_data = 16;
        runtime.props.num_allocated_vgprs = 128;
        return runtime;
    }
    Shader::Info MakeInfo(const CorpusShader& shader) const {
        return Shader::Info{runtime_.hw_stage, runtime_.sw_stage, Shader::ShaderParams{.user_data = user_, .code = code_, .hash = shader.hash}};
    }

    std::vector<u32> code_;
    UserData user_;
    Shader::Profile profile_;
    Shader::Pools pools_;
    Shader::RuntimeInfo runtime_;
    Shader::Info info_;
    Shader::IR::Program program_;
};

// ------------------------------------------------------------- comparing programs ---

struct Mixed {
    u64 value = 0xCBF29CE484222325;
    void Add(u64 more) { value = (value ^ more) * 0x100000001B3; }
};
/// One number for a whole program: its control flow, instructions, arguments and where each came from. SPIR-V and GLSL are
/// written from nothing else.
inline u64 Fingerprint(const Shader::IR::Program& program) {
    namespace IR = Shader::IR;
    using Type = IR::AbstractSyntaxNode::Type;
    std::unordered_map<const IR::Block*, u64> blocks;
    std::unordered_map<const IR::Inst*, u64> places;
    for (const auto& node : program.syntax_list) {
        if (node.type != Type::Block) continue;
        blocks.emplace(node.data.block, blocks.size() + 1);
        for (const auto& inst : node.data.block->Instructions()) places.emplace(&inst, places.size() + 1);
    }
    Mixed mixed;
    const auto block = [&](const IR::Block* one) { mixed.Add(blocks.contains(one) ? blocks.at(one) : 0); };
    const auto value = [&](const IR::Value& one) {
        mixed.Add(one.IsImmediate());
        mixed.Add(one.IsImmediate() ? one.Hash() : places.contains(one.Inst()) ? places.at(one.Inst()) : 0);
    };
    for (const auto& node : program.syntax_list) {
        mixed.Add(u64(node.type));
        switch (node.type) {
        case Type::Block:
            for (const auto& inst : node.data.block->Instructions()) {
                mixed.Add(u64(inst.GetOpcode()));
                mixed.Add(inst.Flags<u32>());
                for (size_t i = 0; i < inst.NumArgs(); ++i) {
                    value(inst.Arg(i));
                    if (inst.GetOpcode() == IR::Opcode::Phi) block(inst.PhiBlock(i));
                }
            }
            break;
        case Type::If: value(node.data.if_node.cond); block(node.data.if_node.body); block(node.data.if_node.merge); break;
        case Type::EndIf: block(node.data.end_if.merge); break;
        case Type::Loop: block(node.data.loop.body); block(node.data.loop.continue_block); block(node.data.loop.merge); break;
        case Type::Repeat: value(node.data.repeat.cond); block(node.data.repeat.loop_header); block(node.data.repeat.merge); break;
        case Type::Break: value(node.data.break_node.cond); block(node.data.break_node.merge); block(node.data.break_node.skip); break;
        default: break;
        }
    }
    return mixed.value;
}
/// Values and conditions used before the place that makes them. Only a phi may look ahead.
inline u32 EarlyReads(const Shader::IR::Program& program) {
    namespace IR = Shader::IR;
    using Type = IR::AbstractSyntaxNode::Type;
    std::unordered_map<const IR::Inst*, bool> made;
    for (const auto& node : program.syntax_list) {
        if (node.type != Type::Block) continue;
        for (const auto& inst : node.data.block->Instructions()) made.emplace(&inst, false);
    }
    u32 early = 0;
    const auto use = [&](const IR::Value& value) {
        if (value.IsImmediate()) return;
        const auto found = made.find(value.Inst());
        early += found != made.end() && !found->second;
    };
    for (const auto& node : program.syntax_list) {
        if (node.type == Type::If) use(node.data.if_node.cond);
        if (node.type == Type::Repeat) use(node.data.repeat.cond);
        if (node.type == Type::Break) use(node.data.break_node.cond);
        if (node.type != Type::Block) continue;
        for (const auto& inst : node.data.block->Instructions()) {
            for (size_t i = 0; i < inst.NumArgs() && inst.GetOpcode() != IR::Opcode::Phi; ++i) use(inst.Arg(i));
            made[&inst] = true;
        }
    }
    return early;
}
/// A register's name chosen at run time: no instruction can read that.
inline u32 ChosenRegisters(const Shader::IR::Program& program) {
    u32 found = 0;
    for (const auto* block : program.blocks) {
        for (const auto& inst : block->Instructions()) found += inst.GetOpcode() == Shader::IR::Opcode::GetUserData && !inst.Arg(0).IsImmediate();
    }
    return found;
}
inline u64 Fingerprint(const std::vector<u32>& words) {
    Mixed mixed;
    for (const u32 word : words) mixed.Add(word);
    return words.empty() ? 0 : mixed.value;
}

struct Comparison {
    u64 now = 0, before = 0, spirv_now = 0, spirv_before = 0; ///< SPIR-V of shaders with loops only
    u32 wrong_now = 0, wrong_before = 0;                       ///< values read before they are made, registers chosen at run time

    /// The same program, or another one because the old one was wrong and this one is not.
    bool Preserved() const { return wrong_now == 0 && (wrong_before != 0 || (now == before && spirv_now == spirv_before)); }
};
inline Comparison Compare(const CorpusShader& shader, const UserData& user) {
    Comparison out;
    {
        Translation now(shader, user, Recompiler::Now);
        out.now = Fingerprint(now.Program());
        out.wrong_now = EarlyReads(now.Program()) + ChosenRegisters(now.Program());
        if (shader.loops && out.wrong_now == 0) out.spirv_now = Fingerprint(now.Spirv());
    }
    Translation before(shader, user, Recompiler::Before);
    out.before = Fingerprint(before.Program());
    out.wrong_before = EarlyReads(before.Program()) + ChosenRegisters(before.Program());
    if (shader.loops && out.wrong_before == 0) out.spirv_before = Fingerprint(before.Spirv());
    return out;
}

// ------------------------------------------------------------- the child ---

enum class Hlsl { NotAsked, Accepted, EndlessLoop, OtherError, NotConverted };

/// Direct3D's own compiler for every pixel shader with a loop and one in eight of the others.
inline Hlsl AskDirect3D(const CorpusShader& shader, size_t index, const std::string& text) {
    if (!kDirect3D || shader.kind != Pixel || !(shader.loops || index % 8 == 0)) return Hlsl::NotAsked;
    const std::string hlsl = ToHlsl(text, shader.loops);
    if (hlsl.empty()) return Hlsl::NotConverted;
    const auto verdict = CompileHlsl(hlsl);
    if (!verdict.available) return Hlsl::NotAsked;
    return verdict.compiled ? Hlsl::Accepted : verdict.message.find("X4029") != std::string::npos ? Hlsl::EndlessLoop : Hlsl::OtherError;
}
inline std::string TextFile(size_t index, Target target, u32 kind) {
    return (target == Target::Gles300 ? "es" : "gl") + std::to_string(index) + (kind == Pixel ? ".frag" : ".vert");
}
/// --corpus <first> <step> <folder>: the shaders first, first + step..., one line when each begins and one when it is done.
inline int CorpusChild(char** arguments) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const auto corpus = ReadCorpus();
    const size_t step = std::stoul(arguments[1]);
    const fs::path folder = arguments[2];
    for (size_t i = std::stoul(arguments[0]); i < corpus.shaders.size(); i += step) {
        const auto& shader = corpus.shaders[i];
        std::printf("begin %zu\n", i);
        const GuestInputs inputs(shader);
        const auto compared = Compare(shader, inputs.user);
        u32 refused = 0;
        auto hlsl = Hlsl::NotAsked;
        for (const Target target : {Target::Gles300, Target::Desktop330}) {
            if (shader.kind == Compute) break; // neither OpenGL path has a compute stage
            Translation translation(shader, inputs.user, Recompiler::Now);
            const auto stage = translation.Glsl(target);
            if (!stage.error.empty()) {
                std::printf("refused %zu %s\n", i, stage.error.c_str());
                ++refused;
                continue;
            }
            const std::string text = shader.kind == Pixel ? Linked(stage) : Shader::Backend::GLSL::LinkStages(stage, nullptr, PrimitiveExpansion::None).vertex;
            WriteText(folder / TextFile(i, target, shader.kind), text);
            if (target == Target::Gles300) hlsl = AskDirect3D(shader, i, text);
        }
        std::printf("done %zu %" PRIx64 " %" PRIx64 " %" PRIx64 " %" PRIx64 " %u %u %u %d\n", i, compared.now, compared.before, compared.spirv_now, compared.spirv_before,
                    compared.wrong_now, compared.wrong_before, refused, int(hlsl));
    }
    return 0;
}

// ------------------------------------------------------------- the results ---

struct Judged {
    bool done = false;
    Comparison compared;
    u32 refused = 0;                                ///< by the GLSL emitter, of the two texts
    Hlsl hlsl = Hlsl::NotAsked;
    std::array<bool, 2> written{}, accepted{};      ///< OpenGL ES 3.00, desktop 3.30
};
struct Results {
    Corpus corpus;
    std::vector<Judged> shaders;
    bool Here() const { return !corpus.shaders.empty(); }
};
inline fs::path g_corpus_program;
inline constexpr size_t kWorkers = 4, kMostRestarts = 40, kBatch = 40;

inline void RunWorker(size_t worker, const fs::path& folder, std::vector<Judged>& shaders) {
    size_t from = worker;
    for (size_t attempt = 0; attempt <= kMostRestarts && from < shaders.size(); ++attempt) {
        const fs::path said = folder / ("said" + std::to_string(worker) + "-" + std::to_string(attempt));
        Shell(Quoted(g_corpus_program) + " --corpus " + std::to_string(from) + " " + std::to_string(kWorkers) + " " + Quoted(folder) + " > " + Quoted(said));
        std::ifstream file(said);
        size_t open = shaders.size();
        for (std::string line; std::getline(file, line);) {
            std::istringstream words(line);
            std::string what;
            size_t index = 0;
            words >> what >> index;
            if (what == "begin") open = index;
            if (what == "refused") std::printf("note: shader %zu: %s\n", index, line.c_str());
            if (what != "done" || index >= shaders.size()) continue;
            auto& one = shaders[index];
            int hlsl = 0;
            words >> std::hex >> one.compared.now >> one.compared.before >> one.compared.spirv_now >> one.compared.spirv_before >> std::dec >> one.compared.wrong_now >>
                one.compared.wrong_before >> one.refused >> hlsl;
            one.done = !words.fail();
            one.hlsl = Hlsl(hlsl);
            open = shaders.size();
        }
        if (open >= shaders.size()) return; // it reached the end, or never started
        from = open + kWorkers;
    }
}
inline bool Accepts(const fs::path& folder, std::span<const std::string> names, const std::string& log) {
    std::string command = Quoted(TSR_GLSLANG);
    for (const auto& name : names) command += " " + Quoted(folder / name);
    return Shell(command + " > " + Quoted(folder / log)) == 0;
}
/// glslang on many files at a time, and one by one where a batch fails.
inline void AskGlslang(const fs::path& folder, Results& results) {
    struct Text {
        size_t shader, target;
        std::string name;
    };
    std::vector<Text> texts;
    for (size_t i = 0; i < results.shaders.size(); ++i) {
        for (size_t t = 0; t < 2; ++t) {
            const auto name = TextFile(i, t ? Target::Desktop330 : Target::Gles300, results.corpus.shaders[i].kind);
            results.shaders[i].written[t] = results.shaders[i].done && fs::exists(folder / name);
            if (results.shaders[i].written[t]) texts.push_back({i, t, name});
        }
    }
    std::vector<char> good(texts.size(), 0);
    std::atomic<size_t> next{0};
    const auto work = [&](size_t worker) {
        const std::string log = "glslang" + std::to_string(worker);
        for (size_t at = next.fetch_add(kBatch); at < texts.size(); at = next.fetch_add(kBatch)) {
            std::vector<std::string> names;
            for (size_t i = at; i < std::min(at + kBatch, texts.size()); ++i) names.push_back(texts[i].name);
            const bool all = Accepts(folder, names, log);
            for (size_t i = 0; i < names.size(); ++i) good[at + i] = all || Accepts(folder, std::span(&names[i], 1), log);
        }
    };
    {
        std::vector<std::jthread> workers;
        for (size_t i = 0; i < kWorkers; ++i) workers.emplace_back(work, i);
    }
    for (size_t i = 0; i < texts.size(); ++i) results.shaders[texts[i].shader].accepted[texts[i].target] = good[i];
}
/// All of it, once for all the scenarios.
inline const Results& Processed() {
    static const Results results = [] {
        Results out{.corpus = ReadCorpus(), .shaders = {}};
        if (!out.Here()) return out;
        out.shaders.resize(out.corpus.shaders.size());
        const fixture::TempFolder folder;
        {
            std::vector<std::jthread> workers;
            for (size_t i = 0; i < kWorkers; ++i) workers.emplace_back([&, i] { RunWorker(i, folder.path(), out.shaders); });
        }
        AskGlslang(folder.path(), out);
        return out;
    }();
    return results;
}

} // namespace lab06
