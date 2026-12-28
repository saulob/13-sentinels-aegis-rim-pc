// Guest pixel shaders through the port's own recompiler and GLSL emitter, then run by bugreports06_glsl.h and, on Windows,
// compiled by the Direct3D compiler ANGLE uses. The shaders are small ones assembled here and the game's own, read from the
// real boot images where they are. No context, no device, no window.
#pragma once

#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "announced.h"
#include "bugreports06_glsl.h"

#ifdef _WIN32
#include "tsr_win_compat.h"
#include <windows.h>
#include <d3dcommon.h>
#endif

#include "shader_recompiler/backend/glsl/emit_glsl.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/profile.h"
#include "shader_recompiler/recompiler.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/amdgpu/regs.h"

namespace lab06 {

using Shader::Backend::GLSL::PrimitiveExpansion;
using Shader::Backend::GLSL::Target;
namespace fs = std::filesystem;

// ------------------------------------------------------------- made-up shaders ---

/// Scalar operands: a register, or a small constant.
inline constexpr u32 S(u32 number) { return number; }
inline constexpr u32 V(u32 number) { return 256 + number; }
inline constexpr u32 K(s32 value) { return value >= 0 ? 128u + u32(value) : 192u + u32(-value); } // -16..64
inline constexpr u32 kVcc = 106, kExec = 126, kLiteral = 255;

enum Sop2 : u32 { ADD = 0, SUB = 1, AND = 14, OR = 16, XOR = 18, SHL = 30, SHR = 32, MUL = 38 };
enum Compare : u32 { EQ_I = 0, NE_I = 1, GT_I = 2, GE_I = 3, LT_I = 4, LE_I = 5, EQ_U = 6, NE_U = 7, GT_U = 8, GE_U = 9, LT_U = 10, LE_U = 11 };
enum Branch : u32 { ALWAYS = 2, IF_FALSE = 4, IF_TRUE = 5, IF_VCCZ = 6, IF_EXECZ = 8, IF_EXECNZ = 9 };

/// A pixel shader in GCN machine code. Its user data arrive in s0..s15 and `Out` is what it returns.
class Assembler {
public:
    Assembler& Op(Sop2 op, u32 to, u32 a, u32 b) { return Put(2u << 30 | u32(op) << 23 | to << 16 | b << 8 | a); }
    Assembler& Op1(u32 op, u32 to, u32 from) { return Put(0x17Du << 23 | to << 16 | op << 8 | from); }
    Assembler& Mov(u32 to, u32 from) { return Op1(3, to, from); }
    Assembler& Load(u32 to, u32 value) { return Mov(to, kLiteral).Put(value); }
    Assembler& Cmp(Compare op, u32 a, u32 b) { return Put(0x17Eu << 23 | u32(op) << 16 | b << 8 | a); }
    Assembler& Label(int name) {
        labels_[name] = code_.size();
        return *this;
    }
    Assembler& Jump(Branch when, int name) {
        jumps_.emplace_back(code_.size(), name);
        return Put(0x17Fu << 23 | u32(when) << 16);
    }
    Assembler& VMov(u32 to, u32 from) { return Put(0x7E000000 | to << 17 | 1u << 9 | from); }
    Assembler& ToFloat(u32 to, u32 from) { return Put(0x7E000000 | to << 17 | 6u << 9 | from); }
    /// v_cmp_<op>_u32 vcc, a, v<b>
    Assembler& VCmp(u32 op, u32 a, u32 b) { return Put(0x7C000000 | (0xC0 + op) << 17 | b << 9 | a); }
    Assembler& VAdd(u32 to, u32 a, u32 b) { return Put(37u << 25 | to << 17 | b << 9 | a); }
    Assembler& SaveExec(u32 to) { return Op1(0x24, to, kVcc); }
    Assembler& ExecFrom(u32 from) { return Op1(4, kExec, from); }
    /// image_sample v[to..to+3], v[at..at+1], s[0:7], s[8:11]
    Assembler& Sample(u32 to, u32 at) { return Put(0xF0800F00).Put(2u << 21 | to << 8 | at); }
    /// Colour from four vector registers, and the end.
    Assembler& Out(u32 r, u32 g, u32 b, u32 a, u32 target = 0, bool last = true) {
        Put(0xF800000F | target << 4 | u32(last) << 11 | u32(last) << 12);
        Put(r | g << 8 | b << 16 | a << 24);
        return last ? End() : *this;
    }
    /// One scalar register in every channel.
    Assembler& Return(u32 scalar) { return VMov(0, scalar).Out(0, 0, 0, 0); }
    Assembler& End() { return Put(0xBF810000); }
    Assembler& Put(u32 word) {
        code_.push_back(word);
        return *this;
    }
    std::vector<u32> Code() const {
        auto code = code_;
        for (const auto& [at, name] : jumps_) code[at] |= u16(s32(labels_.at(name)) - s32(at) - 1);
        code.insert(code.begin(), {0xBEEB03FF, u32(code.size() / 2)}); // as every shader of the console starts
        return code;
    }

private:
    std::vector<u32> code_;
    std::vector<std::pair<size_t, int>> jumps_;
    std::map<int, size_t> labels_;
};

/// What a shader returns for each set of user data; the first word is s0.
struct Case {
    std::vector<u32> user;
    u32 expected;
};
/// A loop the way a compiler writes it, what it takes and what it returns.
struct Shape {
    const char* name;
    std::vector<u32> code;
    std::vector<Case> cases;
};

// ------------------------------------------------------------- the recompiler ---

using UserData = std::array<u32, 16>;

struct Recompiled {
    Shader::Backend::GLSL::Stage stage;
    std::string text; ///< the whole fragment shader, as the driver gets it
    std::vector<u32> registers{}; ///< the user data it reads, in the order of its uniform
};
struct Setup {
    Target target = Target::Gles300;
    AmdGpu::NumberFormat number = AmdGpu::NumberFormat::Float;
    u32 targets = 1;
};

inline Shader::RuntimeInfo FragmentRuntime(const std::vector<u32>& code, const Setup& setup) {
    Shader::RuntimeInfo runtime{};
    runtime.Initialize(Shader::HwStage::Fragment, Shader::SwStage::Fragment);
    runtime.props.num_user_data = 16;
    runtime.props.num_allocated_vgprs = 32;
    auto& fragment = runtime.hw.fs;
    fragment.en_flags.persp_center_ena = fragment.addr_flags.persp_center_ena = 1;
    fragment.num_inputs = 8;
    fragment.num_samples = 1;
    for (u32 i = 0; i < 8; ++i) fragment.inputs[i].param_index = u8(i);
    // Half of a register for each channel, or a whole one: the export instruction tells.
    bool whole = false;
    for (size_t i = 0; i + 1 < code.size(); ++i) whole |= code[i] >> 26 == 0x3E && ((code[i] >> 4) & 63) < 8 && !(code[i] & 0x400);
    for (u32 i = 0; i < setup.targets; ++i) {
        auto& color = fragment.color_buffers[i];
        color.data_format = setup.number == AmdGpu::NumberFormat::Float || setup.number == AmdGpu::NumberFormat::Uint
                                ? AmdGpu::DataFormat::Format32_32_32_32 : AmdGpu::DataFormat::Format8_8_8_8;
        color.num_format = setup.number;
        color.export_format = whole ? AmdGpu::ShaderExportFormat::ABGR_32 : AmdGpu::ShaderExportFormat::ABGR_FP16;
        color.swizzle = AmdGpu::IdentityMapping;
    }
    return runtime;
}

inline std::string Linked(const Shader::Backend::GLSL::Stage& stage) {
    Shader::Backend::GLSL::Stage vertex;
    vertex.target = stage.target;
    vertex.output_mask = 0xFF;
    return Shader::Backend::GLSL::LinkStages(vertex, &stage, PrimitiveExpansion::None).fragment;
}

/// `user` is read as the game leaves it: descriptors where the shader looks for them.
inline Recompiled Recompile(const std::vector<u32>& code, const UserData& user = {}, const Setup& setup = {}, u64 hash = 0xB06) {
    Shader::Profile profile{};
    profile.max_viewport_width = profile.max_viewport_height = 16384;
    profile.subgroup_size = 64;
    auto runtime = FragmentRuntime(code, setup);
    Shader::Pools pools;
    Shader::Info info{Shader::HwStage::Fragment, Shader::SwStage::Fragment, Shader::ShaderParams{.user_data = user, .code = code, .hash = hash}};
    const auto program = Shader::TranslateProgram(code, pools, info, runtime, profile);
    Recompiled out;
    out.stage = Shader::Backend::GLSL::EmitGLSL(profile, runtime, program, setup.target);
    if (!out.stage.error.empty()) throw std::runtime_error("the emitter refused a shader: " + out.stage.error);
    out.text = Linked(out.stage);
    for (u32 i = 0; i < 16; ++i) {
        if (info.ud_mask.mask & 1u << i) out.registers.push_back(i);
    }
    return out;
}

inline UserData Descriptors() {
    AmdGpu::Image image{};
    image.width = 1919;
    image.height = 1079;
    image.data_format = 10;
    image.type = 9;
    image.base_address = 0x1000;
    image.dst_sel_x = 4;
    image.dst_sel_y = 5;
    image.dst_sel_z = 6;
    image.dst_sel_w = 7;
    AmdGpu::Buffer constants{};
    constants.base_address = 0x100000;
    constants.stride = 16;
    constants.num_records = 4096;
    constants.data_format = 14;
    constants.num_format = 7;
    UserData user{};
    std::memcpy(user.data(), &image, sizeof(image));
    std::memcpy(user.data() + 12, &constants, sizeof(constants));
    return user;
}

// ------------------------------------------------------------- running them ---

inline std::vector<glsl::Value> UserUniform(const UserData& user) {
    std::vector<glsl::Value> out;
    for (size_t i = 0; i < 4; ++i) out.push_back(glsl::Uints({user[i * 4], user[i * 4 + 1], user[i * 4 + 2], user[i * 4 + 3]}));
    return out;
}
/// A smooth picture: every texel is known without a texture.
inline glsl::Value Picture(const std::string&, const glsl::Value& at) {
    return glsl::Floats({0.5f + 0.25f * at.F(0), 0.25f + 0.5f * at.F(1), 0.125f * (at.F(0) + at.F(1)) + 0.25f, 1.0f});
}
inline glsl::Outcome Run(const std::string& text, const UserData& user = {}, const std::vector<u32>& constants = {}, float x = 0.5f, float y = 0.5f) {
    glsl::Shader shader(text);
    shader.uniforms["fs_ud"] = UserUniform(user);
    shader.uniforms["fs_buffers"] = std::vector<glsl::Value>(16, glsl::Uints({0, u32(constants.size())}));
    shader.ring = constants;
    shader.sampler = Picture;
    for (int i = 0; i < 8; ++i) shader.inputs["tsr_p" + std::to_string(i)] = glsl::Floats({x, y, 0, 1});
    return shader.Run();
}
inline glsl::Outcome Run(const Recompiled& shader, const UserData& user = {}, const std::vector<u32>& constants = {}, float x = 0.5f, float y = 0.5f) {
    UserData sent{};
    for (size_t i = 0; i < shader.registers.size(); ++i) sent[i] = user[shader.registers[i]];
    return Run(shader.text, sent, constants, x, y);
}
inline u32 Red(const glsl::Outcome& outcome) { return outcome.outputs.at("frag0").bits[0]; }

inline UserData Words(const std::vector<u32>& words) {
    UserData user{};
    std::ranges::copy(words, user.begin());
    return user;
}
/// Ends, reads nothing unwritten, shifts within range and returns this.
inline bool Returns(const std::string& text, const Case& one) {
    const auto outcome = Run(text, Words(one.user));
    return !outcome.endless && !outcome.unwritten && !outcome.bad_shift && !outcome.discarded && Red(outcome) == one.expected;
}
inline bool ReturnsAll(const std::string& text, const std::vector<Case>& cases) {
    return std::ranges::all_of(cases, [&](const Case& one) { return Returns(text, one); });
}

// ------------------------------------------------------------- the game's shaders ---

struct GameShader {
    u32 hash = 0;
    std::vector<u32> code;
    bool jumps_back = false;
};
struct Build {
    const char* key;
    const char* label;
};
inline constexpr std::array<Build, 9> kBuilds{{{"CUSA19610-1.00", "USA 1.00"}, {"CUSA19610-1.01", "USA 1.01"}, {"CUSA19610-1.02", "USA 1.02"},
                                               {"CUSA19620-1.00", "Europe 1.00"}, {"CUSA19620-1.01", "Europe 1.01"}, {"CUSA10602-1.00", "Japan 1.00"},
                                               {"CUSA10602-1.03", "Japan 1.03"}, {"CUSA10602-1.04", "Japan 1.04"}, {"CUSA18093-1.00", "Asia 1.00"}}};
/// The pixel shader of the report, and the ones that take its place in the other builds.
inline constexpr u32 kReported = 0x33DBD628;

inline fs::path ImageFile(const std::string& key) {
    const char* named = std::getenv("TSR_TEST_IMAGES");
    const fs::path folder = named && *named ? fs::path(reinterpret_cast<const char8_t*>(named)) : fs::path(TSR_SOURCE_DIR) / "cache" / "test-images";
    return folder / key / "boot.bin";
}

inline std::string ReadImage(const std::string& key) {
    std::ifstream file(ImageFile(key), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), {});
}
/// Every pixel shader inside a boot image, without its descriptors.
inline std::vector<GameShader> ShadersIn(const std::string& image) {
    std::vector<GameShader> found;
    for (size_t at = image.find("OrbShdr"); at != std::string::npos; at = image.find("OrbShdr", at + 1)) {
        AmdGpu::BinaryInfo about;
        std::memcpy(&about, image.data() + at, sizeof(about));
        if (about.type != 0) continue;
        for (size_t back = 8; back < 0x10000 && back <= at; back += 4) {
            std::array<u32, 2> words;
            std::memcpy(words.data(), image.data() + at - back, sizeof(words));
            if (words[0] != 0xBEEB03FF || size_t(words[1] + 1) * 8 != back) continue;
            GameShader shader{.hash = u32(about.shader_hash), .code = std::vector<u32>(about.length / 4)};
            std::memcpy(shader.code.data(), image.data() + at - back, shader.code.size() * 4);
            // s_branch and s_cbranch_*, with a negative distance.
            shader.jumps_back = std::ranges::any_of(shader.code, [](u32 word) { return word >= 0xBF820000 && word < 0xBF8A0000 && s16(word) < 0; });
            found.push_back(std::move(shader));
            break;
        }
    }
    return found;
}
/// Those with a loop, which all take one texture, one sampler and one constant buffer.
inline const std::vector<GameShader>& LoopShaders(const std::string& key) {
    static std::map<std::string, std::vector<GameShader>> known;
    const auto [at, fresh] = known.try_emplace(key);
    if (fresh) {
        at->second = ShadersIn(ReadImage(key));
        std::erase_if(at->second, [](const GameShader& shader) { return !shader.jumps_back; });
    }
    return at->second;
}
inline bool ImageHere(const Build& build) {
    if (!LoopShaders(build.key).empty()) return true;
    fixture::Skip(std::string("the real boot image of ") + build.label + " is not here (cache\\test-images or TSR_TEST_IMAGES)");
    return false;
}
inline const GameShader* Reported() {
    if (!ImageHere(kBuilds[0])) return nullptr;
    const auto& shaders = LoopShaders(kBuilds[0].key);
    const auto found = std::ranges::find(shaders, kReported, &GameShader::hash);
    REQUIRE(found != shaders.end());
    return &*found;
}

// The constants of the game's filter passes: samples of offset x, offset y, unused, weight, then what each pass reads.
inline std::vector<u32> FilterConstants(float samples) {
    std::vector<u32> out(0x240);
    const auto set = [&](size_t at, float value) { out[at] = std::bit_cast<u32>(value); };
    for (u32 i = 0; i < 128; ++i) {
        set(i * 4, float(i % 11) * 0.03f - 0.15f);
        set(i * 4 + 1, float(i % 7) * 0.04f - 0.12f);
        set(i * 4 + 3, 0.01f + float(i % 5) * 0.002f);
    }
    set(0x200, 1.0f); // right and bottom of the picture, or an exponent
    set(0x201, samples);
    for (u32 i = 0; i < 4; ++i) set(0x204 + i, 1.0f);
    return out;
}
/// The reported shader's own arithmetic, written from its machine code: 127 weighted samples inside the picture.
inline std::array<float, 3> ReportedByHand(const std::vector<u32>& constants, float x, float y) {
    const auto at = [&](size_t index) { return std::bit_cast<float>(constants[index]); };
    float weight = 0, sums[3]{};
    for (u32 i = 0; i < 127; ++i) {
        const float u = at(i * 4) + x, v = at(i * 4 + 1) + y, w = at(i * 4 + 3);
        if (std::min(u, v) < 0.0f || at(0x201) < v || at(0x200) < u) continue;
        const auto texel = Picture("", glsl::Floats({u, v}));
        weight = w + weight;
        for (int c = 0; c < 3; ++c) sums[c] = w * texel.F(c) + sums[c];
    }
    const float scale = 1.0f / weight;
    return {scale * sums[0], scale * sums[1], scale * sums[2]};
}
inline bool MatchesReported(const std::string& text) {
    const auto user = Descriptors();
    auto constants = FilterConstants(1.0f);
    for (const auto& [x, y] : {std::pair{0.5f, 0.5f}, {0.05f, 0.1f}, {0.95f, 0.9f}}) {
        const auto outcome = Run(text, user, constants, x, y);
        if (outcome.endless || outcome.unwritten || outcome.iterations != 127) return false;
        const auto expected = ReportedByHand(constants, x, y);
        for (int c = 0; c < 3; ++c) {
            if (std::fabs(outcome.outputs.at("frag0").F(c) - expected[size_t(c)]) > 1e-5f) return false;
        }
    }
    return true;
}

// ------------------------------------------------------------- defects ---

inline std::string Replaced(std::string text, const std::string& from, const std::string& to) {
    const size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}
/// The text 0.1.0 wrote for the same shader: the block that reads a loop's phis before the loop instead of inside it.
inline std::string AsIn010(const std::string& text) {
    std::vector<std::string> lines;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        lines.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    const auto reads_phi = [](const std::string& line) {
        const size_t equals = line.find('=');
        return line.starts_with('v') && equals != std::string::npos && line.substr(equals + 1) == "phi" + line.substr(1, equals - 1) + ";";
    };
    for (size_t i = lines.size(); i-- > 0;) {
        if (lines[i] != "do{") continue;
        while (i + 1 < lines.size() && reads_phi(lines[i + 1])) {
            std::swap(lines[i], lines[i + 1]);
            ++i;
        }
    }
    std::string out;
    for (const auto& line : lines) out += line + "\n";
    return out;
}

// ------------------------------------------------------------- Direct3D's compiler ---

struct Verdict {
    bool available = false, compiled = false;
    std::string message{}; ///< errors only, without the folder the compiler puts before them
    double milliseconds = 0;
};
enum class Flags : u32 { Default = 1u << 15, SkipValidation = 1u << 1, SkipOptimization = 1u << 2 };

#ifdef _WIN32
inline constexpr bool kDirect3D = true;
inline Verdict CompileHlsl(const std::string& hlsl, Flags flags = Flags::Default) {
    using Compile = HRESULT(WINAPI*)(const void*, SIZE_T, const char*, const void*, void*, const char*, const char*, UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const auto compile = [] {
        const HMODULE library = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return library ? reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(library, "D3DCompile"))) : nullptr;
    }();
    Verdict verdict;
    if (!compile) return verdict;
    verdict.available = true;
    ID3DBlob *code = nullptr, *errors = nullptr;
    const auto start = std::chrono::steady_clock::now();
    verdict.compiled = SUCCEEDED(compile(hlsl.data(), hlsl.size(), "fakepath", nullptr, nullptr, "main", "ps_5_0", UINT(flags), 0, &code, &errors)) && code;
    verdict.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (errors) {
        const std::string all(static_cast<const char*>(errors->GetBufferPointer()), strnlen(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()));
        for (size_t at = all.find("error "); at != std::string::npos; at = all.find("error ", at + 1)) verdict.message += all.substr(at, all.find('\n', at) - at) + "\n";
        errors->Release();
    }
    if (code) code->Release();
    return verdict;
}
#else
inline constexpr bool kDirect3D = false;
inline Verdict CompileHlsl(const std::string&, Flags = Flags::Default) { return {}; }
#endif

inline std::string Quoted(const fs::path& path) { return "\"" + path.string() + "\""; }
inline int Shell(std::string command) {
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    return std::system(command.c_str());
}
inline void WriteText(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
/// glslang's judgement of a shader in the language it is written in.
inline bool GlslangAccepts(const std::string& text, const char* stage = ".frag") {
    static std::map<std::string, bool> known; // the builds share most of their shaders
    if (const auto found = known.find(text); found != known.end()) return found->second;
    const fixture::TempFolder folder;
    const fs::path file = folder.path() / (std::string("shader") + stage);
    WriteText(file, text);
    return known[text] = Shell(Quoted(TSR_GLSLANG) + " " + Quoted(file) + " > " + Quoted(folder.path() / "said.txt")) == 0;
}
/// HLSL of a GLSL ES shader by SPIRV-Cross: another translator than ANGLE's, the same statements. With `first_level`, it samples
/// the first level, like ANGLE inside a loop that is left early.
inline std::string ToHlsl(const std::string& text, bool first_level = true) {
    const fixture::TempFolder folder;
    const fs::path source = folder.path() / "shader.frag", binary = folder.path() / "shader.spv", out = folder.path() / "shader.hlsl";
    WriteText(source, Replaced(text, "#version 300 es", "#version 310 es"));
    const fs::path cross = fs::path(TSR_GLSLANG).parent_path() / (kDirect3D ? "spirv-cross.exe" : "spirv-cross");
    if (Shell(Quoted(TSR_GLSLANG) + " -V -R --auto-map-locations --auto-map-bindings " + Quoted(source) + " -o " + Quoted(binary) + " > " + Quoted(folder.path() / "said.txt")) ||
        Shell(Quoted(cross) + " " + Quoted(binary) + " --hlsl --shader-model 50 --output " + Quoted(out))) return {};
    std::ifstream file(out, std::ios::binary);
    std::string hlsl((std::istreambuf_iterator<char>(file)), {});
    for (size_t at = first_level ? hlsl.find(".Sample(") : std::string::npos; at != std::string::npos; at = hlsl.find(".Sample(", at + 1)) {
        int depth = 0;
        size_t end = at + 7;
        do {
            depth += hlsl[end] == '(' ? 1 : hlsl[end] == ')' ? -1 : 0;
            ++end;
        } while (depth);
        hlsl.insert(end - 1, ", 0.0");
        hlsl.replace(at, 8, ".SampleLevel(");
    }
    return hlsl;
}
inline Verdict Direct3DCompiles(const std::string& text, Flags flags = Flags::Default) {
    static std::map<std::pair<std::string, Flags>, Verdict> known;
    if (!kDirect3D) return {};
    const auto [at, added] = known.try_emplace({text, flags});
    if (added) {
        const std::string hlsl = ToHlsl(text);
        REQUIRE(!hlsl.empty());
        at->second = CompileHlsl(hlsl, flags);
    }
    return at->second;
}
/// On Linux this part of a scenario does not run, and says so.
inline void NoDirect3D() {
    std::printf("note: the Direct3D compiler is a part of Windows: here only the portable checks of this scenario ran\n");
}

} // namespace lab06
