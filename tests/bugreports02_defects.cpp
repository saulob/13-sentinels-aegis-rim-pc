// The tests of report 13S-V7K86M with one chosen defect in the descriptor checks or the shader identity, for the
// counterproofs. The renderer's own source is compiled here with calls that spoil it, so that production has no switch.
#define TSR_BR02_DEFECT 1
#pragma clang diagnostic ignored "-Wunused-private-field" // only shows where the class is compiled whole
#ifdef _WIN32
#include "tsr_win_compat.h"
#endif
#include <algorithm>
#include <bitset>
#include <cstring>
#include <optional>
#include <type_traits>
#include <xxhash.h>

#include "common/hash.h"
#include "shader_recompiler/backend/bindings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/frontend/fetch_shader.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/profile.h"
#include "video_core/renderer_vulkan/vk_pipeline_common.h"
#include "video_core/renderer_vulkan/vk_pipeline_recovery.h"

namespace Shader {
struct VsAttribSpecialization;
struct StageSpecialization;
} // namespace Shader

// What the chosen defect makes of the identity of a vertex shader or a pipeline.
namespace spoilt {
AmdGpu::NumberConversion Conversion(AmdGpu::NumberConversion right, const AmdGpu::Buffer& sharp, Shader::VsAttribSpecialization& spec);
AmdGpu::NumberClass Class(AmdGpu::NumberClass right);
AmdGpu::CompMapping Selectors(AmdGpu::CompMapping right);
size_t KeyBytes(size_t right);
size_t Permutation(size_t right);
std::vector<u32> Code(std::vector<u32> right);
Shader::StageSpecialization Filed(const Shader::StageSpecialization& right);
void Inferred(Shader::StageSpecialization& spec);
bool ReadsTwice();

template <typename Sharp, typename Spec> struct Of {
    const Sharp& sharp;
    Spec& spec;
    static constexpr bool vertex = std::is_same_v<Spec, Shader::VsAttribSpecialization>;
};
template <typename Sharp, typename Spec> AmdGpu::NumberConversion operator|(AmdGpu::NumberConversion right, Of<Sharp, Spec> of) {
    if constexpr (of.vertex) {
        return Conversion(right, of.sharp, of.spec);
    }
    return right;
}
template <typename Sharp, typename Spec> AmdGpu::NumberClass operator|(AmdGpu::NumberClass right, Of<Sharp, Spec>) { return Class(right); }
template <typename Sharp, typename Spec> AmdGpu::CompMapping operator|(AmdGpu::CompMapping right, Of<Sharp, Spec> of) { return of.vertex ? Selectors(right) : right; }
} // namespace spoilt

#define GetNumberConversion() GetNumberConversion() | spoilt::Of{sharp, spec}
#define GetNumberClass(format) GetNumberClass(format) | spoilt::Of{sharp, spec}
#define DstSelect() DstSelect() | spoilt::Of{sharp, spec}
#include "shader_recompiler/specialization.h"
#undef GetNumberConversion
#undef GetNumberClass
#undef DstSelect

#define memcmp(a, b, size) memcmp(a, b, spoilt::KeyBytes(size))
#define XXH3_64bits(data, size) XXH3_64bits(data, spoilt::KeyBytes(size))
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#undef memcmp
#undef XXH3_64bits

#include "bugreports02_tests.cpp"

namespace Shader::Gcn {
class PerhapsStableFetchInputs {
public:
    explicit PerhapsStableFetchInputs(const Info& info, FetchShaderSnapshot captured = {}) {
        if (!spoilt::ReadsTwice()) {
            stable_.emplace(info, std::move(captured));
        }
    }

private:
    std::optional<StableFetchInputs> stable_;
};
} // namespace Shader::Gcn
namespace Shader::Backend::SPIRV {
using spoilt::Code;
}
// The renderer is compiled with its own warnings, not with the stricter ones of the tests.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#define HashCombine(seed, index) HashCombine(seed, spoilt::Permutation(index))
#define EmitSPIRV(...) Code(Shader::Backend::SPIRV::EmitSPIRV(__VA_ARGS__))
#define AddPermut(module, spec) AddPermut(module, spoilt::Filed(spec))
#define RegisterShaderMeta(info, fetch, spec, hash, index) RegisterShaderMeta(info, fetch, spoilt::Filed(spec), hash, index)
#define StableFetchInputs PerhapsStableFetchInputs
#include "../gpu/shadps4/video_core/renderer_vulkan/vk_pipeline_cache.cpp"
#include "../gpu/shadps4/video_core/renderer_opengl/gl_shader_cache.cpp"
#undef HashCombine
#undef EmitSPIRV
#undef AddPermut
#undef RegisterShaderMeta
#undef StableFetchInputs
#define InferConversions() InferConversions(), spoilt::Inferred(spec)
#include "../gpu/shadps4/video_core/renderer_vulkan/vk_pipeline_serialization.cpp"
#undef InferConversions

#define CheckVertexBuffer CorrectVertexBuffer
#define CheckBufferConversion CorrectBufferConversion
#define CheckBufferFormat CorrectBufferFormat
#define CheckSampler CorrectSampler
#define ReadBorderColor CorrectBorderColor
#define HasHostFormat CorrectHostFormat
namespace AmdGpu::GuestDescriptors {
bool CorrectHostFormat(DataFormat data_format, NumberFormat num_format) noexcept;
}
#include "../gpu/shadps4/video_core/amdgpu/guest_descriptor.cpp"
#include "../gpu/shadps4/video_core/amdgpu/guest_border_color.cpp"
#undef CheckVertexBuffer
#undef CheckBufferConversion
#undef CheckBufferFormat
#undef CheckSampler
#undef ReadBorderColor
#undef HasHostFormat

#define ScrubText CorrectScrubText
#include "../launcher/log_scrubber.cpp"
#undef ScrubText
#pragma clang diagnostic pop

namespace {

int defect = 0;

/// Called before every start of the renderer.
void DefectBeforeStart() {
    if (defect == 331) {
        Vulkan::vulkan_entry_point = nullptr; // as in a program that never chose the simulated driver
    }
}

[[noreturn]] void Watchdog() {
    std::printf("watchdog: the recovery never ends\n");
    std::fflush(stdout);
    std::_Exit(kEndless);
}

} // namespace

void SetDefect(int number) {
    defect = number;
    std::printf("defect %d of the counterproofs is in force\n", number);
}
// Between two draws, on the GPU thread.
void DefectBetweenDraws(Vulkan::PipelineCache& pipelines) {
    if (defect == 162 && Checks::Rejections(Kind::Sampler)) {
        Probe::Forget(pipelines);
    }
}

namespace spoilt {

AmdGpu::NumberConversion Conversion(AmdGpu::NumberConversion right, const AmdGpu::Buffer& sharp, Shader::VsAttribSpecialization& spec) {
    using enum AmdGpu::NumberConversion;
    static std::atomic<u8> leftover{0};
    switch (defect) {
    case 311:
    case 313:
    case 314:
    case 315:
        return None;
    case 312:
        return right == UintToUscaled || right == Uint32ToUnorm ? right : None;
    case 323:
        spec.reserved[1] = ++leftover;
        return right;
    case 324:
        spec.reserved[0] = u8(sharp.base_address >> 8);
        return right;
    case 329:
        return gl_driver.next > 1 ? None : right; // only once OpenGL runs
    case 330:
        spec.reserved[0] = u8(sharp.data_format);
        return right;
    default:
        return right;
    }
}
AmdGpu::NumberClass Class(AmdGpu::NumberClass right) { return defect == 314 || defect == 315 ? AmdGpu::NumberClass::Float : right; }
AmdGpu::CompMapping Selectors(AmdGpu::CompMapping right) { return defect == 322 ? AmdGpu::IdentityMapping : right; }
size_t KeyBytes(size_t right) {
    using Key = Vulkan::GraphicsPipelineKey;
    return defect == 321 && right == sizeof(Key) ? offsetof(Key, vertex_buffer_formats) : right;
}
size_t Permutation(size_t right) { return defect == 326 ? 0 : right; }
std::vector<u32> Code(std::vector<u32> right) {
    for (size_t at = 5; defect == 319 && at < right.size(); at += std::max(1u, right[at] >> 16)) {
        if ((right[at] & 0xFFFF) == u32(spv::Op::OpConvertSToF)) {
            right[at] = (right[at] & 0xFFFF0000) | u32(spv::Op::OpConvertUToF);
        }
    }
    return right;
}
Shader::StageSpecialization Filed(const Shader::StageSpecialization& right) {
    auto spec = right;
    for (auto& attribute : spec.vs_attribs) {
        if (defect == 320 && attribute.num_class == AmdGpu::NumberClass::Uint) {
            attribute.num_conversion = u8(AmdGpu::NumberConversion::UintToUscaled);
        }
    }
    return spec;
}
void Inferred(Shader::StageSpecialization& spec) {
    for (auto& attribute : spec.vs_attribs) {
        if (defect == 325) {
            attribute.num_conversion = 0;
        } else if (defect == 327) {
            attribute.num_conversion = Shader::VsAttribSpecialization::UnknownConversion;
        }
    }
}
bool ReadsTwice() { return defect == 328; }

} // namespace spoilt

namespace AmdGpu::GuestDescriptors {

void CheckVertexBuffer(Buffer& buffer, u64 shader, u64 slot) noexcept {
    static std::atomic<bool> rejected_before{false};
    const Buffer original = buffer;
    const bool other_gpu = defect == 167 && driver.gpu.vendor != 0x1002;
    const bool other_region = defect == 168 && Common::ElfInfo::Instance().GameSerial() != "CUSA10602";
    if (defect == 151 || defect == 152 || other_gpu || other_region) {
        return;
    }
    if (defect == 155 && HasHostFormat(buffer.GetDataFmt(), buffer.GetNumberFmt())) {
        return; // a host format is taken for all there is to check
    }
    if (defect == 170 && buffer.data_format == 15) {
        buffer = NullAttribute(); // and nobody is told
        return;
    }
    if ((defect == 316 && buffer.num_format == kUscaled) || (defect == 318 && buffer.num_format == kSscaled)) {
        buffer.num_format = defect == 316 ? kUnorm : kUscaled;
    } else if (defect == 317 && buffer.num_format == kSscaled) {
        buffer.num_format = kSnorm;
    }
    const u64 before = Rejections(Kind::VertexBuffer);
    CorrectVertexBuffer(buffer, shader, slot);
    const bool rejected = Rejections(Kind::VertexBuffer) != before;
    const bool unused = !rejected && original.data_format == 0;
    switch (defect) {
    case 153:
        if (rejected) {
            buffer = original;
            buffer.data_format = u32(DataFormat::Format8_8_8_8);
            buffer.num_format = u32(NumberFormat::Unorm);
        }
        break;
    case 154:
        if (unused) {
            buffer = original;
        }
        break;
    case 159:
        buffer = original;
        break;
    case 160:
    case 161:
        if (rejected) {
            buffer = {};
        }
        break;
    case 163:
        if (slot == 1 && (rejected || rejected_before)) {
            buffer = NullAttribute();
        }
        break;
    case 164:
        // The draw that was rejected is whole; the ones after it lose their geometry.
        if (!rejected && slot == 1 && rejected_before) {
            rejected_before = false;
            defect = -164;
        }
        break;
    case -164:
        buffer = NullAttribute();
        break;
    case 166:
        for (const auto start = std::chrono::steady_clock::now(); rejected;) {
            buffer = original; // read again until it is valid, which nothing ensures
            if (HasHostFormat(buffer.GetDataFmt(), buffer.GetNumberFmt())) {
                break;
            }
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(1)) {
                Watchdog();
            }
        }
        break;
    case 171:
        if (rejected) {
            std::printf("GPU: guest vertex buffer rejected: again\n");
        }
        break;
    case 173:
        if (rejected && !g_defect_save.empty()) {
            std::ofstream(g_defect_save, std::ios::binary | std::ios::app) << "damaged";
        }
        break;
    case 174:
        if (rejected) {
            __atomic_store_n(&runtime_disabled_optimizations, ~0ull, __ATOMIC_RELAXED);
        }
        break;
    default:
        break;
    }
    rejected_before = rejected_before || rejected;
}
void CheckBufferConversion(Buffer& buffer, u64 shader, u64 slot) noexcept { CorrectBufferConversion(buffer, shader, slot); }
bool CheckBufferFormat(const Buffer& sharp, DataFormat data_format, NumberFormat num_format, u64 shader, u64 slot) noexcept {
    return defect == 157 || CorrectBufferFormat(sharp, data_format, num_format, shader, slot);
}
void CheckSampler(Sampler& sampler, u64 shader, u64 slot) noexcept {
    const Sampler original = sampler;
    if (defect == 156) {
        return;
    }
    const u64 before = Rejections(Kind::Sampler);
    CorrectSampler(sampler, shader, slot);
    if (defect == 169 && Rejections(Kind::Sampler) != before) {
        static std::atomic<u64> next{0};
        sampler.min_lod.Assign(++next); // never the same sampler twice
    }
    if (defect == 175) {
        sampler.max_aniso.Assign(original.max_aniso.Value());
    }
}
bool ReadBorderColor(VAddr table, u32 index, float (&color)[4]) noexcept {
    if (defect != 165) {
        return CorrectBorderColor(table, index, color);
    }
    std::memcpy(color, reinterpret_cast<const void*>(table + u64(index) * sizeof(color)), sizeof(color));
    return true;
}
bool HasHostFormat(DataFormat data_format, NumberFormat num_format) noexcept {
    return defect == 158 || CorrectHostFormat(data_format, num_format);
}

} // namespace AmdGpu::GuestDescriptors

namespace tsr {
std::string ScrubText(std::string_view text, const PrivateFacts& facts) {
    return defect == 172 ? std::string(text) : CorrectScrubText(text, facts);
}
} // namespace tsr
