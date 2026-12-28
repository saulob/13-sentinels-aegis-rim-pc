// Both stages of a program as the port gives them to a driver, and the rules by which a driver links them: GLSL 3.30 section
// 4.3 and GLSL ES 3.00 sections 4.3 and 4.5, over the declarations of the two texts.
#pragma once

#include <sstream>

#include "bugreports06_shapes.h"

namespace lab06 {

// ------------------------------------------------------------- two real stages ---

/// A vertex shader that writes a position and this many parameters.
inline std::vector<u32> WritesParameters(u32 count) {
    Assembler a;
    a.VMov(4, kHalf).VMov(5, kOne);
    a.Put(0xF80008CF).Put(4 | 4 << 8 | 5 << 16 | 5u << 24);
    for (u32 i = 0; i < count; ++i) a.Put(0xF800000F | (32 + i) << 4).Put(4 | 5 << 8 | 4 << 16 | 5u << 24);
    return a.End().Code();
}
/// v<to>: one channel of an interpolated parameter.
inline Assembler& Interpolate(Assembler& a, u32 to, u32 parameter, u32 channel) {
    return a.Put(0xC8000000 | to << 18 | parameter << 10 | channel << 8).Put(0xC8010000 | to << 18 | parameter << 10 | channel << 8 | 1);
}
/// A pixel shader that returns the sum of these parameters.
inline std::vector<u32> ReadsParameters(const std::vector<u32>& parameters) {
    Assembler a;
    for (u32 c = 0; c < 4; ++c) a.VMov(8 + c, K(0));
    for (const u32 parameter : parameters) {
        for (u32 c = 0; c < 4; ++c) Interpolate(a, 4, parameter, c).Put(3u << 25 | (8 + c) << 17 | 4u << 9 | V(8 + c));
    }
    return a.Out(8, 9, 10, 11).Code();
}
inline Shader::Backend::GLSL::Stage VertexStage(const std::vector<u32>& code, Target target) {
    Shader::Profile profile{};
    profile.max_viewport_width = profile.max_viewport_height = 16384;
    profile.subgroup_size = 64;
    Shader::RuntimeInfo runtime{};
    runtime.Initialize(Shader::HwStage::Vertex, Shader::SwStage::Vertex);
    runtime.props.num_user_data = 16;
    runtime.props.num_input_vgprs = 3;
    runtime.props.num_allocated_vgprs = 32;
    const UserData user{};
    Shader::Pools pools;
    Shader::Info info{Shader::HwStage::Vertex, Shader::SwStage::Vertex, Shader::ShaderParams{.user_data = user, .code = code, .hash = 0xB06}};
    const auto program = Shader::TranslateProgram(code, pools, info, runtime, profile);
    auto stage = Shader::Backend::GLSL::EmitGLSL(profile, runtime, program, target);
    if (!stage.error.empty()) throw std::runtime_error("the emitter refused a vertex shader: " + stage.error);
    return stage;
}
struct LinkedPair {
    std::string vertex, fragment;
};
inline LinkedPair Stages(const std::vector<u32>& pixels, u32 written, Target target) {
    const auto vertex = VertexStage(WritesParameters(written), target);
    const auto fragment = Recompile(pixels, {}, {.target = target});
    const auto sources = Shader::Backend::GLSL::LinkStages(vertex, &fragment.stage, PrimitiveExpansion::None);
    return {sources.vertex, sources.fragment};
}

// ------------------------------------------------------------- the rules ---

struct Declared {
    std::string type, precision, qualifiers;
};
struct Interface {
    std::string version;
    std::map<std::string, Declared> in, out, uniforms;
};
/// The global declarations of a shader. A type without a precision of its own has the default one.
inline Interface InterfaceOf(const std::string& text) {
    Interface found;
    std::string code;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with("#version")) found.version = line;
        if (!line.starts_with('#')) code += line + "\n";
    }
    std::map<std::string, std::string> defaults;
    const auto declare = [&](std::string statement) {
        std::string layout;
        if (const size_t at = statement.find("layout("); at != std::string::npos) {
            const size_t end = statement.find(')', at) + 1;
            layout = statement.substr(at, end - at);
            std::erase(layout, ' ');
            statement.erase(at, end - at);
        }
        if (statement.find_first_of("(){}=") != std::string::npos) return;
        std::istringstream words(statement);
        std::string storage, type, name;
        Declared one;
        one.qualifiers = layout;
        for (std::string word; words >> word;) {
            if (word == "in" || word == "out" || word == "uniform" || word == "precision") storage = word;
            else if (word == "highp" || word == "mediump" || word == "lowp") one.precision = word;
            else if (word == "flat" || word == "noperspective" || word == "centroid" || word == "sample") one.qualifiers += word + " ";
            else if (word == "smooth") continue; // the same as nothing
            else if (type.empty()) type = word;
            else name = word;
        }
        if (storage == "precision") defaults[type] = one.precision;
        if (storage.empty() || name.empty()) return;
        one.type = type;
        if (one.precision.empty()) {
            const char* scalar = type.starts_with("vec") || type.starts_with("mat") || type == "float" ? "float" : type.find("sampler") == std::string::npos ? "int" : type.c_str();
            one.precision = defaults[scalar];
        }
        if (name.find('[') != std::string::npos) {
            one.type += name.substr(name.find('['));
            name.erase(name.find('['));
        }
        (storage == "in" ? found.in : storage == "out" ? found.out : found.uniforms)[name] = one;
    };
    int depth = 0;
    std::string statement;
    for (const char letter : code) {
        depth += letter == '{' ? 1 : letter == '}' ? -1 : 0;
        if (depth == 0 && (letter == ';' || letter == '}')) {
            if (letter == ';') declare(statement);
            statement.clear();
        } else if (depth == 0) {
            statement += letter;
        }
    }
    return found;
}
/// Why a driver may not link these two; empty when it must.
inline std::vector<std::string> LinkProblems(const std::string& vertex, const std::string& fragment) {
    const auto writes = InterfaceOf(vertex), reads = InterfaceOf(fragment);
    std::vector<std::string> problems;
    if (writes.version != reads.version) problems.push_back("two versions of the language");
    for (const auto& [name, input] : reads.in) {
        const auto output = writes.out.find(name);
        if (output == writes.out.end()) {
            problems.push_back(name + " is read and never written");
            continue;
        }
        if (output->second.type != input.type) problems.push_back(name + " has two types");
        if (output->second.qualifiers != input.qualifiers) problems.push_back(name + " is interpolated in two ways or has two places");
    }
    const bool es = reads.version.ends_with(" es");
    for (const auto& [name, uniform] : reads.uniforms) {
        const auto other = writes.uniforms.find(name);
        if (other == writes.uniforms.end()) continue;
        if (other->second.type != uniform.type) problems.push_back("the uniform " + name + " has two types");
        if (es && other->second.precision != uniform.precision) problems.push_back("the uniform " + name + " has two precisions");
    }
    return problems;
}
/// glslang's own link of the two stages into one program.
inline bool GlslangLinks(const std::string& vertex, const std::string& fragment) {
    const fixture::TempFolder folder;
    WriteText(folder.path() / "stage.vert", vertex);
    WriteText(folder.path() / "stage.frag", fragment);
    return Shell(Quoted(TSR_GLSLANG) + " -l " + Quoted(folder.path() / "stage.vert") + " " + Quoted(folder.path() / "stage.frag") + " > " + Quoted(folder.path() / "said.txt")) == 0;
}

} // namespace lab06
