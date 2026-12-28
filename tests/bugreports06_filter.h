// The reported pass, one sample at a time: what it reads, where, and what it makes of it, against the same filter written in
// C++ from its description and not from the text the port emits.
#pragma once

#include "bugreports06_shapes.h"

namespace lab06 {

using Texel = std::array<float, 3>;
using Texture = std::function<Texel(float u, float v)>;
using Place = std::array<float, 2>;

struct Taken {
    glsl::Outcome outcome;
    std::vector<Place> at; ///< where each sample was taken, in order
    Texel Colour() const {
        const auto& value = outcome.outputs.at("frag0");
        return {value.F(0), value.F(1), value.F(2)};
    }
    bool Ends() const { return !outcome.endless && !outcome.unwritten && !outcome.discarded; }
};
inline constexpr u32 kSamples = 127, kConstants = 0x240, kLimits = 0x200;

/// The code of the reported pass from the real image, or nothing.
inline std::string FilterText(Target target = Target::Gles300) {
    const auto* reported = Reported();
    return reported ? Recompile(reported->code, Descriptors(), {.target = target}, reported->hash).text : std::string{};
}
inline Taken Take(const std::string& text, const std::vector<u32>& constants, float x, float y, const Texture& texture) {
    Taken taken;
    glsl::Shader shader(text);
    shader.uniforms["fs_ud"] = UserUniform(Descriptors());
    shader.uniforms["fs_buffers"] = std::vector<glsl::Value>(16, glsl::Uints({0, u32(constants.size())}));
    shader.ring = constants;
    shader.sampler = [&](const std::string&, const glsl::Value& at) {
        taken.at.push_back({at.F(0), at.F(1)});
        const auto [r, g, b] = texture(at.F(0), at.F(1));
        return glsl::Floats({r, g, b, 1.0f});
    };
    for (int i = 0; i < 8; ++i) shader.inputs["tsr_p" + std::to_string(i)] = glsl::Floats({x, y, 0, 1});
    taken.outcome = shader.Run();
    return taken;
}

struct Sample {
    float x, y, weight;
};
/// 127 samples and what follows them in memory, which the pass must not touch.
inline std::vector<u32> ConstantsOf(const std::vector<Sample>& samples) {
    std::vector<u32> out(kConstants);
    for (size_t i = 0; i < samples.size() && i < kLimits / 4; ++i) {
        out[i * 4] = std::bit_cast<u32>(samples[i].x);
        out[i * 4 + 1] = std::bit_cast<u32>(samples[i].y);
        out[i * 4 + 3] = std::bit_cast<u32>(samples[i].weight);
    }
    for (u32 i = 0; i < 2; ++i) out[kLimits + i] = std::bit_cast<u32>(1.0f); // right and bottom of the picture
    return out;
}
/// Every place and every weight different, and all of them inside the picture seen from its middle.
inline std::vector<Sample> DifferentSamples(u32 count = kSamples) {
    std::vector<Sample> out;
    for (u32 i = 0; i < count; ++i) out.push_back({float(i) / 512 - 0.125f, 0.2f - float(i) / 400, 0.5f + float(i) / 64});
    return out;
}
/// The weighted average of the samples inside the picture, summed from the last to the first in double precision.
inline Texel Average(const std::vector<Sample>& samples, float x, float y, const Texture& texture) {
    double weight = 0, sums[3]{};
    for (size_t i = samples.size(); i-- > 0;) {
        const float u = samples[i].x + x, v = samples[i].y + y;
        if (u < 0 || v < 0 || u > 1 || v > 1) continue;
        const auto texel = texture(u, v);
        weight += samples[i].weight;
        for (size_t c = 0; c < 3; ++c) sums[c] += double(samples[i].weight) * texel[c];
    }
    return {float(sums[0] / weight), float(sums[1] / weight), float(sums[2] / weight)};
}
inline bool Close(const Texel& a, const Texel& b, float most = 2e-5f) {
    return std::fabs(a[0] - b[0]) <= most && std::fabs(a[1] - b[1]) <= most && std::fabs(a[2] - b[2]) <= most;
}

inline Texel Smooth(float u, float v) { return {0.5f + 0.25f * u, 0.25f + 0.5f * v, 0.125f * (u + v)}; }
inline Texel Checkerboard(float u, float v) {
    const bool light = (int(std::floor(u * 32)) + int(std::floor(v * 32))) & 1;
    return light ? Texel{1, 0.75f, 0.5f} : Texel{0, 0.25f, 0.125f};
}
/// Another value for every texel of a 512 x 512 picture, the same in every run.
inline Texel Varied(float u, float v) {
    u32 hash = u32(int(std::floor(u * 512))) * 0x9E3779B1u ^ u32(int(std::floor(v * 512))) * 0x85EBCA77u;
    hash = (hash ^ hash >> 15) * 0xC2B2AE3Du;
    return {float(hash & 255) / 255, float(hash >> 8 & 255) / 255, float(hash >> 16 & 255) / 255};
}

/// Everything asked of the pass at once: as many samples as there are, each at its place, and the average of them.
inline bool FiltersExactly(const std::string& text, const std::vector<Sample>& samples, const Texture& texture) {
    const auto taken = Take(text, ConstantsOf(samples), 0.5f, 0.5f, texture);
    if (!taken.Ends() || taken.outcome.iterations != samples.size() || taken.at.size() != samples.size()) return false;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (taken.at[i] != Place{samples[i].x + 0.5f, samples[i].y + 0.5f}) return false;
    }
    return Close(taken.Colour(), Average(samples, 0.5f, 0.5f, texture));
}

} // namespace lab06
