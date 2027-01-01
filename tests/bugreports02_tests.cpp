// Guest descriptors the host cannot convert (report 13S-V7K86M): the renderer's own descriptor reads, pipeline creation
// and sampler creation over a simulated driver. No graphics card, window, game or save; a simulated GPU proves nothing
// about a real one.
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <csignal>
#include <link.h>
#include <malloc.h>
#include <sys/resource.h>
#include <sys/wait.h>
#endif

#include "common/elf_info.h"
#include "common/hash.h"
#include "common/path_util.h"
#include "common/serdes.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/frontend/fetch_shader.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/ir/basic_block.h"
#include "shader_recompiler/ir/ir_emitter.h"
#include "shader_recompiler/ir/passes/ir_passes.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/recompiler.h"
#include "shader_recompiler/resource.h"
#include "shader_recompiler/specialization.h"
#include "video_core/amdgpu/guest_descriptor.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/amdgpu/regs_color.h"
#include "video_core/cache_files.h"
#include "video_core/cache_storage.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_pipeline_serialization.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/image_info.h"
#include "video_core/texture_cache/sampler.h"

#include "bugreports02_gl.h"
#include "bugreports02_saves.h"
#include "log_scrubber.h"
#include "tsr_aspect.h"

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace Vulkan {
bool LoadShaderMeta(Serialization::Archive& ar, Shader::Info& info, std::optional<Shader::Gcn::FetchShaderData>& fetch_shader_data,
                    Shader::StageSpecialization& spec, size_t& perm_idx);
struct PipelineCacheProbe {
    static const GraphicsPipeline* Draw(PipelineCache& cache, const GraphicsPipelineKey& key, const Shader::Info& vertex,
                                        const Shader::Info& fragment, const std::optional<Shader::Gcn::FetchShaderData>& fetch,
                                        vk::ShaderModule module) {
        cache.sel.graphics_key = key;
        cache.sel.fetch_shader = fetch;
        for (u32 i = 0; fetch && !cache.instance.IsVertexInputDynamicState() && i < fetch->attributes.size(); ++i) {
            const auto sharp = fetch->attributes[i].GetSharp(vertex);
            cache.sel.graphics_key.vertex_buffer_formats[i] = LiverpoolToVK::SurfaceFormat(sharp.GetDataFmt(), sharp.GetNumberFmt());
        }
        cache.sel.infos.fill(nullptr);
        cache.sel.modules.fill(nullptr);
        for (const auto* info : {&vertex, &fragment}) {
            cache.sel.infos[u32(info->sw_stage)] = info;
            cache.sel.modules[u32(info->sw_stage)] = module;
        }
        return cache.CompileGraphics();
    }
    static size_t Published(const PipelineCache& cache) { return cache.graphics_pipelines.size(); }
    static WarmUpCounts Counts(const PipelineCache& cache) { return cache.CountWarmUp(); }
    static void Pump(PipelineCache& cache) { cache.PumpWarmUp(); }
    static void Forget(PipelineCache& cache) { cache.graphics_pipelines.clear(); }
};
} // namespace Vulkan

/// Every simulated session allocates the page table of the whole guest address space, and giving its memory back to the
/// system each time cost more than the session: a block that large stays here for the next one.
namespace large_blocks {
constexpr size_t kLarge = size_t(64) << 20;
struct Block {
    std::atomic<void*> memory;
    std::atomic<bool> used;
    size_t size;
};
Block blocks[4];
std::mutex mutex;

void* Take(size_t size) noexcept {
    std::scoped_lock lock{mutex};
    for (Block& block : blocks) {
        if (block.memory && !block.used && block.size == size) {
            block.used = true;
            return block.memory;
        }
    }
    void* const memory = std::malloc(size);
    for (Block& block : blocks) {
        if (memory && !block.memory) {
            block.size = size;
            block.used = true;
            block.memory = memory;
            break;
        }
    }
    return memory;
}
bool Keep(void* memory) noexcept {
    for (Block& block : blocks) {
        if (memory && block.memory == memory) {
            block.used = false;
            return true;
        }
    }
    return false;
}
/// Another process is about to need what no session of this one is using.
void GiveBack() noexcept {
    std::scoped_lock lock{mutex};
    for (Block& block : blocks) {
        if (block.memory && !block.used) {
            std::free(block.memory.exchange(nullptr));
        }
    }
}
size_t Kept() noexcept {
    std::scoped_lock lock{mutex};
    size_t bytes = 0;
    for (const Block& block : blocks) {
        bytes += block.memory && !block.used ? block.size : 0;
    }
    return bytes;
}
} // namespace large_blocks

void* operator new(size_t size) {
    void* const memory = size >= large_blocks::kLarge ? large_blocks::Take(size) : std::malloc(std::max<size_t>(size, 1));
    if (!memory) {
        throw std::bad_alloc();
    }
    return memory;
}
void operator delete(void* memory) noexcept {
    if (!large_blocks::Keep(memory)) {
        std::free(memory);
    }
}
void operator delete(void* memory, size_t) noexcept { operator delete(memory); }

void DefectBetweenDraws(Vulkan::PipelineCache& pipelines); // only in the program that carries the defects
void SetDefect(int number);

namespace {

namespace fs = std::filesystem;
namespace Checks = AmdGpu::GuestDescriptors;
using fixture::About;
using Checks::Kind;
using Vulkan::LiverpoolToVK::TrySurfaceFormat;
using Probe = Vulkan::PipelineCacheProbe;

void CheckIs(long long received, long long expected, const char* what, int line) {
    fixture::Check(received == expected, line,
                   received == expected ? std::string(what) : fmt::format("{}: received {}, expected {}", what, received, expected));
}
#define CHECK_IS(received, expected) CheckIs(static_cast<long long>(received), static_cast<long long>(expected), #received, __LINE__)

std::string g_program; // this executable, run again for the counterproofs and what a process prints

// ------------------------------------------------------- guest descriptors ---

// The V# as the game's memory holds it.
AmdGpu::Buffer Vsharp(u32 data_format, u32 num_format, u32 stride = 16, u32 records = 4, u64 base = 0x10'0000'1000,
                      u32 type = 0) {
    AmdGpu::Buffer buffer{};
    buffer.base_address = base;
    buffer.stride = stride;
    buffer.num_records = records;
    buffer.dst_sel_x = 4;
    buffer.dst_sel_y = 5;
    buffer.dst_sel_z = 6;
    buffer.dst_sel_w = 7;
    buffer.data_format = data_format;
    buffer.num_format = num_format;
    buffer.type = type;
    return buffer;
}
AmdGpu::Buffer Filled(int byte) {
    AmdGpu::Buffer buffer;
    std::memset(&buffer, byte, sizeof(buffer));
    return buffer;
}
AmdGpu::Buffer Good() { return Vsharp(10, 0); }       // RGBA8 Unorm
AmdGpu::Buffer Reported() { return Vsharp(15, 7); }   // the values in the player's log
bool Same(const AmdGpu::Buffer& a, const AmdGpu::Buffer& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }
u32 Format(const AmdGpu::Buffer& buffer) { return u32(TrySurfaceFormat(buffer.GetDataFmt(), buffer.GetNumberFmt())); }
constexpr u32 kNullFormat = VK_FORMAT_R32G32B32A32_SFLOAT;

// A vertex shader whose fetch shader reads its V#s from a table behind the first user data pair.
class Vertex {
public:
    explicit Vertex(std::vector<AmdGpu::Buffer> sharps, u64 hash = 0xABCD0001) : table(std::move(sharps)) {
        table.resize(16);
        Point(table.data());
        info = std::make_unique<Shader::Info>(Shader::HwStage::Vertex, Shader::SwStage::Vertex,
                                              Shader::ShaderParams{.user_data = user_data, .code = code, .hash = hash});
    }
    void Point(const AmdGpu::Buffer* at) { std::memcpy(user_data.data(), &at, sizeof(at)); }
    static Shader::Gcn::VertexAttribute Attr(u32 index, u8 instance = 0) {
        return {.semantic = u8(index), .dest_vgpr = 0, .num_elements = 4, .sgpr_base = 0, .dword_offset = u8(index * 4),
                .instance_data = instance, .inst_offset = 0};
    }
    AmdGpu::Buffer Read(u32 index) const { return Attr(index).GetSharp(*info); }

    std::vector<AmdGpu::Buffer> table;
    std::array<u32, 16> user_data{};
    std::array<u32, 8> code{};
    std::unique_ptr<Shader::Info> info;
};

struct Resolved {
    Vulkan::VertexInputs<vk::VertexInputAttributeDescription2EXT> attributes;
    Vulkan::VertexInputs<vk::VertexInputBindingDescription2EXT> bindings;
    Vulkan::VertexInputs<AmdGpu::Buffer> buffers;
};
// What the rasterizer asks of the pipeline for every draw with dynamic vertex input.
Resolved Resolve(const Vulkan::GraphicsPipeline& pipeline, u32 rate0 = 2, u32 rate1 = 3) {
    Resolved out;
    Vulkan::VertexInputs<vk::VertexInputBindingDivisorDescriptionEXT> divisors;
    pipeline.GetVertexInputs(out.attributes, out.bindings, divisors, out.buffers, rate0, rate1);
    return out;
}

// The renderer from start-up to exit.
class Session {
public:
    explicit Session(const Gpu& gpu = kRx6600, const char* serial = "CUSA10602", const char* version = "01.00")
        : about_(fmt::format("session: simulated {}, {} {}", gpu.name, serial, version)) {
        driver.Reset(gpu);
        Checks::Reset();
        Common::FS::SetUserPath(Common::FS::PathType::CacheDir, folder_.path());
        Core::Emulator::IdentifyForTest(serial, version);
        RequireSimulatedDriver();
        instance = new Vulkan::Instance(0, false); // its destructor ends Dear ImGui, which never started here
        scheduler_ = std::make_unique<Vulkan::Scheduler>(*instance, false);
        alignas(AmdGpu::Liverpool) static std::byte queue[sizeof(AmdGpu::Liverpool)];
        cache_ = std::make_unique<Vulkan::PipelineCache>(*instance, *scheduler_, reinterpret_cast<AmdGpu::Liverpool*>(queue), 16);
        fragment_ = std::make_unique<Shader::Info>(Shader::HwStage::Fragment, Shader::SwStage::Fragment,
                                                   Shader::ShaderParams{.user_data = none_, .code = code_, .hash = 0xF001});
        module_ = vk::ShaderModule{reinterpret_cast<VkShaderModule>(driver.New("a module of the test"))};
    }
    ~Session() {
        cache_->Sync();
        cache_.reset();
        scheduler_.reset();
    }
    // A draw of a pipeline the renderer does not have yet, as on the first frame that needs it.
    const Vulkan::GraphicsPipeline* Draw(u32 id, const Vertex* vertex, std::vector<Shader::Gcn::VertexAttribute> attributes,
                                         bool fetch = true) {
        Vulkan::GraphicsPipelineKey key{};
        key.patch_control_points = id;
        key.prim_type = AmdGpu::PrimitiveType::TriangleList;
        key.polygon_mode = AmdGpu::PolygonMode::Fill;
        key.logic_op = AmdGpu::ColorControl::LogicOp::Copy;
        key.num_samples = key.depth_samples = 1;
        key.stage_hashes[u32(Shader::SwStage::Vertex)] = 0xABCD0000 + id;
        key.stage_hashes[u32(Shader::SwStage::Fragment)] = 0xF001;
        std::optional<Shader::Gcn::FetchShaderData> data;
        if (fetch) {
            data.emplace();
            data->attributes = std::move(attributes);
        }
        return Probe::Draw(*cache_, key, *vertex->info, *fragment_, data, module_);
    }
    const Vulkan::GraphicsPipeline* Draw(u32 id, const Vertex& vertex, u32 attributes = 1) {
        std::vector<Shader::Gcn::VertexAttribute> list;
        for (u32 i = 0; i < attributes; ++i) {
            list.push_back(Vertex::Attr(i));
        }
        return Draw(id, &vertex, std::move(list));
    }
    size_t Published() const { return Probe::Published(*cache_); }

    Vulkan::Instance* instance{};

private:
    About about_;
    fixture::TempFolder folder_;
    std::unique_ptr<Vulkan::Scheduler> scheduler_;
    std::unique_ptr<Vulkan::PipelineCache> cache_;
    std::unique_ptr<Shader::Info> fragment_;
    std::array<u32, 16> none_{};
    std::array<u32, 8> code_{};
    vk::ShaderModule module_;
};

// No pipeline the driver was asked for may carry an undefined vertex format.
bool PublishedOnlyDefinedFormats() {
    std::scoped_lock lock{driver.mutex};
    return std::ranges::all_of(driver.pipelines, [](const auto& inputs) {
        return std::ranges::all_of(inputs, [](const Attribute& a) { return a.format != VK_FORMAT_UNDEFINED; });
    });
}

// The whole path of the report: a draw with this V#, on a GPU with or without dynamic vertex input.
void DrawSurvives(const AmdGpu::Buffer& sharp, const Gpu& gpu, const char* serial = "CUSA10602", const char* version = "01.00",
                  bool rejected = true) {
    Session session(gpu, serial, version);
    Vertex vertex({Good(), sharp, Good()});
    const auto* pipeline = session.Draw(1, vertex, 3);
    REQUIRE(pipeline);
    const Resolved inputs = Resolve(*pipeline);
    CHECK_IS(inputs.attributes.size(), 3);
    CHECK_IS(u32(inputs.attributes[0].format), VK_FORMAT_R8G8B8A8_UNORM);
    CHECK_IS(u32(inputs.attributes[1].format), rejected || !sharp.data_format ? kNullFormat : Format(sharp));
    CHECK_IS(u32(inputs.attributes[2].format), VK_FORMAT_R8G8B8A8_UNORM);
    if (rejected) {
        CHECK_IS(inputs.buffers[1].base_address, 0); // the rasterizer binds the null buffer
        CHECK_IS(inputs.bindings[1].stride, 0);
    }
    CHECK(Same(inputs.buffers[0], Good()) && Same(inputs.buffers[2], Good()));
    CHECK(PublishedOnlyDefinedFormats());
    CHECK_IS(session.Published(), 1);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer) != 0, rejected);
}

Shader::Info PlainInfo(u64 hash) {
    static const std::array<u32, 16> user_data{};
    static const std::array<u32, 8> code{};
    return Shader::Info(Shader::HwStage::Fragment, Shader::SwStage::Fragment,
                        Shader::ShaderParams{.user_data = user_data, .code = code, .hash = hash});
}
AmdGpu::Sampler ReadSampler(const AmdGpu::Sampler& memory) {
    auto info = PlainInfo(0x5A);
    info.flattened_ud_buf.resize(4);
    std::memcpy(info.flattened_ud_buf.data(), &memory, sizeof(memory));
    Shader::SamplerResource resource{};
    resource.sharp_fetch.offsets = {0, 1, 2, 3};
    resource.sharp_fetch.load_mask = 0xF;
    return resource.GetSharp(info);
}
// The renderer's lowering of one formatted load from this V#, as when the shader is compiled. True when it still
// reads memory, false when the load became constants.
bool Lowers(const AmdGpu::Buffer& memory) {
    auto info = PlainInfo(0x5B);
    info.flattened_ud_buf.resize(4);
    std::memcpy(info.flattened_ud_buf.data(), &memory, sizeof(memory));
    Shader::BufferResource resource{};
    resource.sharp_fetch.offsets = {0, 1, 2, 3};
    resource.sharp_fetch.load_mask = 0xF;
    resource.is_formatted = true;
    info.buffers.push_back(resource);

    Common::ObjectPool<Shader::IR::Inst> pool{64};
    Shader::IR::Block block{pool};
    Shader::IR::Program program{info};
    program.blocks.push_back(&block);
    Shader::IR::IREmitter ir{block};
    Shader::IR::BufferInstInfo flags{};
    (void)ir.LoadBufferFormat(ir.Imm32(0), ir.Imm32(0), flags);
    (void)info.buffers[0].GetSharp(info).GetNumberConversion(); // the specialization asks first
    Shader::Optimization::LowerBufferFormatToRaw(program);
    return std::ranges::any_of(block.Instructions(), [](const Shader::IR::Inst& inst) {
        const std::string name = fmt::format("{}", inst.GetOpcode());
        return name.starts_with("LoadBuffer") && !name.starts_with("LoadBufferFormat");
    });
}
// The texture descriptor a shader's resource reads from guest memory.
AmdGpu::Image ReadImage(const AmdGpu::Image& memory) {
    auto info = PlainInfo(0x5C);
    info.flattened_ud_buf.resize(8);
    std::memcpy(info.flattened_ud_buf.data(), &memory, sizeof(memory));
    Shader::ImageResource resource{};
    resource.sharp_fetch.offsets = {0, 1, 2, 3, 4, 5, 6, 7};
    resource.sharp_fetch.load_mask = 0xFF;
    return resource.GetSharp(info);
}
AmdGpu::Sampler Bytes(u64 raw0, u64 raw1) {
    AmdGpu::Sampler sampler{};
    sampler.raw0 = raw0;
    sampler.raw1 = raw1;
    return sampler;
}
// The sampler the renderer asks the driver for.
VkSamplerCreateInfo Create(Session& session, const AmdGpu::Sampler& sharp, u64 border_table = 0, bool depth = false) {
    AmdGpu::BorderColorBuffer border{};
    border.base_addr = border_table >> 8;
    const VideoCore::Sampler sampler(*session.instance, sharp, border, depth);
    std::scoped_lock lock{driver.mutex};
    return driver.samplers.back();
}

AmdGpu::ColorBuffer Color(u32 data_format, u32 number_type) {
    AmdGpu::ColorBuffer buffer{};
    buffer.base_address = 0x1000;
    buffer.info.format = data_format;
    buffer.info.number_type = number_type;
    buffer.pitch.tile_max = 7;
    buffer.slice.tile_max = 63;
    return buffer;
}

// -------------------------------------------------------------- scenarios ---

void Exact() { DrawSurvives(Reported(), kRx6600); }
void PlayersBuild() { DrawSurvives(Reported(), kRx6600, "CUSA10602", "01.00"); }
void PlayersConfiguration() {
    // Dynamic vertex input, nothing prepared ahead: the descriptor is first converted by the drawing thread.
    Session session(kRx6600);
    CHECK(session.instance->IsVertexInputDynamicState());
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    CHECK_IS(u32(Resolve(*pipeline).attributes[0].format), kNullFormat);
}
void OnDemand() {
    Session session;
    Vertex vertex({Good()});
    CHECK_IS(session.Published(), 0);
    REQUIRE(session.Draw(1, vertex));
    CHECK_IS(session.Published(), 1);
    vertex.table[0] = Reported();
    REQUIRE(session.Draw(2, vertex));
    CHECK_IS(session.Published(), 2);
}
void OnAnotherThread() {
    Session session;
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    u32 format = 0;
    std::thread([&] { format = u32(Resolve(*pipeline).attributes[0].format); }).join();
    CHECK_IS(format, kNullFormat);
}
void StaticInput() {
    DrawSurvives(Reported(), kRx580);
    std::scoped_lock lock{driver.mutex};
    REQUIRE(driver.pipelines.size() == 1);
    CHECK_IS(driver.pipelines[0].size(), 3);
    CHECK_IS(driver.pipelines[0][1].format, kNullFormat);
}
void EarlyPreparation() {
    Session session(kRx580); // the descriptor is converted while the pipeline is built
    Vertex vertex({Reported(), Filled(0xFF)});
    REQUIRE(session.Draw(1, vertex, 2));
    CHECK(PublishedOnlyDefinedFormats());
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 4); // both, for the key and for the pipeline
}
void Recovery() {
    Session session;
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    CHECK_IS(u32(Resolve(*pipeline).attributes[0].format), kNullFormat);
    vertex.table[0] = Good();
    const Resolved inputs = Resolve(*pipeline);
    CHECK_IS(u32(inputs.attributes[0].format), VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(Same(inputs.buffers[0], Good()));
    CHECK_IS(Checks::Recoveries(), 1);
}
void Accepted(u32 data_format, u32 num_format, u32 expected) {
    Vertex vertex({Vsharp(data_format, num_format)});
    CHECK_IS(Format(vertex.Read(0)), expected);
}
void FormatZero() {
    Checks::Reset();
    Vertex vertex({Vsharp(0, 7)});
    const auto read = vertex.Read(0);
    CHECK_IS(Format(read), kNullFormat);
    CHECK_IS(read.base_address, 0);
    CHECK_IS(read.stride, 0);
    CHECK_IS(read.num_records, 4); // the specialization tells an unused attribute from a null descriptor by it
    CHECK_IS(read.dst_sel_w, 7);   // the swizzle may select constants
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void Format15() {
    Vertex vertex({Vsharp(15, 0)});
    CHECK_IS(Format(vertex.Read(0)), kNullFormat);
}
void Before15() { Accepted(14, 7, VK_FORMAT_R32G32B32A32_SFLOAT); }
void After15() {
    // 16 does not fit a V#'s four bits; a T# can hold it.
    CHECK(Checks::HasHostFormat(AmdGpu::DataFormat::Format5_6_5, AmdGpu::NumberFormat::Unorm));
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat(15), AmdGpu::NumberFormat::Unorm));
}
void FloatNumbers() {
    Accepted(13, 7, VK_FORMAT_R32G32B32_SFLOAT);
    Accepted(12, 7, VK_FORMAT_R16G16B16A16_SFLOAT);
}
void ReservedNumbers() {
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat::Format8_8_8_8, AmdGpu::NumberFormat(8)));
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat::Format8_8_8_8, AmdGpu::NumberFormat(15)));
}
void EveryVsharpFormat() {
    Checks::Reset();
    Vertex vertex({Good()});
    u32 kept = 0, replaced = 0, wrong = 0;
    for (u32 data = 0; data < 16; ++data) {
        for (u32 number = 0; number < 8; ++number) {
            vertex.table[0] = Vsharp(data, number);
            const auto read = vertex.Read(0);
            (void)read.GetNumberConversion(); // the fetch shader's translation asks for it
            // Valid: a host format, and a number conversion (SnormNz has one for 8 and 16 bits only).
            const bool valid = data != 0 && Format(vertex.table[0]) != 0 &&
                               AmdGpu::HasNumberConversion(AmdGpu::NumberFormat(number), AmdGpu::DataFormat(data));
            wrong += Format(read) == 0;
            if (valid) {
                wrong += !Same(read, vertex.table[0]);
                ++kept;
            } else {
                wrong += read.base_address != 0 || read.stride != 0;
                ++replaced;
            }
        }
    }
    CHECK_IS(wrong, 0);
    CHECK_IS(kept + replaced, 128);
    CHECK(kept > 40 && replaced > 20);
}
void EveryInternalValue() {
    u32 accepted = 0, wrong = 0;
    for (u32 data = 0; data < 64; ++data) {
        for (u32 number = 0; number < 16; ++number) {
            const auto d = AmdGpu::DataFormat(data);
            const auto n = AmdGpu::NumberFormat(number);
            if (Checks::HasHostFormat(d, n)) {
                ++accepted;
                wrong += u32(Vulkan::LiverpoolToVK::SurfaceFormat(d, n)) == 0; // the conversion that asserts
            }
        }
    }
    CHECK_IS(wrong, 0);
    std::set<std::pair<u32, u32>> table;
    for (const auto& format : Vulkan::LiverpoolToVK::SurfaceFormats()) {
        if (format.vk_format != vk::Format::eUndefined) {
            table.emplace(u32(format.data_format), u32(format.number_format));
        }
    }
    CHECK_IS(accepted, table.size());
}
void ValidFormatsUnchanged() {
    Session session;
    Vertex vertex({Vsharp(10, 0, 4), Vsharp(13, 7, 12), Vsharp(5, 1, 4), Vsharp(4, 4, 4)});
    const auto* pipeline = session.Draw(1, vertex, 4);
    REQUIRE(pipeline);
    const Resolved inputs = Resolve(*pipeline);
    for (u32 i = 0; i < 4; ++i) {
        CHECK(Same(inputs.buffers[i], vertex.table[i]));
        CHECK_IS(inputs.bindings[i].stride, vertex.table[i].stride);
    }
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void RemapsUnchanged() {
    Accepted(7, 7, VK_FORMAT_B10G11R11_UFLOAT_PACK32); // 11_11_10 reads as 10_11_11
    Accepted(11, 0, VK_FORMAT_R32G32_UINT);   // a 32-bit Unorm reads as Uint
    Accepted(10, 2, VK_FORMAT_R8G8B8A8_UINT); // Uscaled reads as Uint
    Accepted(10, 3, VK_FORMAT_R8G8B8A8_SINT); // Sscaled reads as Sint
}
void ColorTargets() {
    CHECK(static_cast<bool>(Color(10, 0)));
    CHECK(!static_cast<bool>(Color(15, 7)));
    CHECK(!static_cast<bool>(Color(10, 2 /* reserved for a color target */)) ==
          (TrySurfaceFormat(Color(10, 2).GetDataFmt(), Color(10, 2).GetNumberFmt()) == vk::Format::eUndefined));
    const VideoCore::ImageInfo info(Color(10, 0), AmdGpu::CbDbExtent{});
    CHECK_IS(u32(info.pixel_format), VK_FORMAT_R8G8B8A8_UNORM);
}
void Textures() {
    CHECK(Checks::HasHostFormat(AmdGpu::DataFormat::FormatBc7, AmdGpu::NumberFormat::Srgb));
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat(15), AmdGpu::NumberFormat::Float));
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat(63), AmdGpu::NumberFormat(15)));
    CHECK(!Checks::HasHostFormat(AmdGpu::DataFormat::Format8, AmdGpu::NumberFormat(14)));
}
void FormattedBuffers() {
    Checks::Reset();
    CHECK(!Lowers(Reported()));
    CHECK(!Lowers(Vsharp(4, 1)));  // 32-bit Snorm
    CHECK(!Lowers(Vsharp(10, 7))); // 8-bit Float
    CHECK_IS(Checks::Rejections(Kind::FormattedBuffer), 3);
    CHECK(Lowers(Good()));
    CHECK(Lowers(Vsharp(14, 7)));
    CHECK(Lowers(Vsharp(5, 7)));
    CHECK(!Lowers(Vsharp(0, 0)));
    CHECK_IS(Checks::Rejections(Kind::FormattedBuffer), 3);
}
void EveryTextureConversion() {
    u32 replaced = 0;
    for (u32 data = 0; data < 64; ++data) {
        for (u32 number = 0; number < 16; ++number) {
            auto image = AmdGpu::Image::Null(false);
            image.data_format = data;
            image.num_format = number;
            const auto read = ReadImage(image);
            (void)read.GetNumberConversion(); // the specialization asks for it
            replaced += read.data_format != data || read.num_format != number;
        }
    }
    CHECK(replaced > 0 && replaced < 64);
}
// Every pair a V# can hold reaches the emitter only if it can be emitted: one that could not would end the process.
void EveryFormattedPair() {
    u32 read = 0;
    for (u32 data = 0; data < 16; ++data) {
        for (u32 number = 0; number < 8; ++number) {
            read += Lowers(Vsharp(data, number));
        }
    }
    CHECK(read > 40 && read < 100);
}
void DepthTargets() {
    using Depth = AmdGpu::DepthBuffer;
    for (const auto z : {Depth::ZFormat::Invalid, Depth::ZFormat::Z16, Depth::ZFormat::Z32Float}) {
        for (const auto stencil : {Depth::StencilFormat::Invalid, Depth::StencilFormat::Stencil8}) {
            const auto format = Vulkan::LiverpoolToVK::DepthFormat(z, stencil);
            CHECK((z == Depth::ZFormat::Invalid && stencil == Depth::StencilFormat::Invalid) || format != vk::Format::eUndefined);
        }
    }
}

void Zeroed() { DrawSurvives(Filled(0), kRx6600, "CUSA10602", "01.00", false); }
void AllOnes() { DrawSurvives(Filled(0xFF), kRx580); }
void PartlyWritten() {
    auto half = Good();
    std::memset(reinterpret_cast<u8*>(&half) + 8, 0xFF, 8); // the second half is not the game's yet
    DrawSurvives(half, kRx6600);
    auto early = Good();
    std::memset(reinterpret_cast<u8*>(&early) + 12, 0, 4); // formats not written yet
    DrawSurvives(early, kRx6600, "CUSA10602", "01.00", false);
}
void NullAddress() {
    Vertex vertex({Vsharp(10, 0, 16, 4, 0)});
    CHECK(Same(vertex.Read(0), vertex.table[0]));
}
// Addresses are not judged by format checks: the renderer binds what is mapped of a stream and the rest reads as zeros.
void StreamAt(u64 base, u32 stride, u32 records, bool mapped) {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        Scene scene;
        scene.table[1] = Sharp(reinterpret_cast<const void*>(base ? base : GuestMemory::Address(scene.uvs)), 11, 7, stride, records);
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        CHECK(Delivers(draws[0], 0, scene.positions, 3));
        CHECK_IS(Delivers(draws[0], 1, scene.uvs, 3), mapped);
        CHECK(Delivers(draws[0], 2, scene.colors, 3));
        CHECK(Delivers(draws[0], 3, scene.normals, 3));
        CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
        CHECK(driver.misuse.empty());
    }
}
constexpr u64 kAddressEnd = u64{1} << 40;
void AddressLimit() { StreamAt(kAddressEnd - 48, 8, 6, false); }
void AddressOverflow() { StreamAt(kAddressEnd - 16, 8, 6, false); }
void SizeOverflow() { StreamAt(0, 8, 0xFFFFFFFF, true); } // the game may announce more vertices than its memory holds
void RecordCounts() {
    Checks::Reset();
    Vertex vertex({Vsharp(15, 7, 16, 0)});
    CHECK_IS(Format(vertex.Read(0)), kNullFormat);
    vertex.table[0] = Vsharp(10, 0, 16, 1'000'000);
    CHECK(Same(vertex.Read(0), vertex.table[0]));
}
void Strides() {
    Session session;
    Vertex vertex({Vsharp(10, 0, 16383, 1)});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    CHECK_IS(Resolve(*pipeline).bindings[0].stride, 16383);
}
void OtherDescriptorType() {
    // The renderer has never read a V#'s type bits: an otherwise convertible stream is drawn whatever they hold.
    VulkanGame game;
    for (u32 type = 0; type < 4; ++type) {
        Scene scene(1 + type);
        scene.table[1].type = type;
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        CHECK(Delivers(draws[0], 1, scene.uvs, 3));
    }
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void ChangedAfterRead() {
    Vertex vertex({Good()});
    const auto first = vertex.Read(0);
    vertex.table[0] = Reported();
    CHECK(Same(first, Good()));
    CHECK_IS(vertex.Read(0).num_records, 0);
}
void ConsistentUse() {
    Session session;
    Vertex vertex({Good(), Reported(), Vsharp(13, 7, 12), Filled(0xFF)});
    const auto* pipeline = session.Draw(1, vertex, 4);
    REQUIRE(pipeline);
    const Resolved inputs = Resolve(*pipeline);
    for (u32 i = 0; i < 4; ++i) {
        CHECK_IS(u32(inputs.attributes[i].format), Format(inputs.buffers[i]));
        CHECK_IS(inputs.bindings[i].stride, inputs.buffers[i].stride);
    }
}
void Reused() {
    Vertex vertex({Good()});
    for (const auto& sharp : {Good(), Vsharp(13, 7, 12), Reported(), Filled(0), Good()}) {
        vertex.table[0] = sharp;
        CHECK(Format(vertex.Read(0)) != 0);
    }
    CHECK(Same(vertex.Read(0), Good()));
}

void ManyBindings() {
    Session session;
    std::vector<AmdGpu::Buffer> sharps;
    for (u32 i = 0; i < 8; ++i) {
        sharps.push_back(Vsharp(10, 0, 4 * (i + 1)));
    }
    Vertex vertex(sharps);
    const auto* pipeline = session.Draw(1, vertex, 8);
    REQUIRE(pipeline);
    const Resolved inputs = Resolve(*pipeline);
    REQUIRE(inputs.bindings.size() == 8);
    for (u32 i = 0; i < 8; ++i) {
        CHECK_IS(inputs.bindings[i].binding, i);
        CHECK_IS(inputs.bindings[i].stride, 4 * (i + 1));
    }
}
void MissingBinding() { DrawSurvives(Filled(0), kRx580, "CUSA10602", "01.00", false); }
void StepRates(u32 rate0, u32 rate1) {
    Session session;
    Vertex vertex({Good(), Reported(), Good()});
    const auto* pipeline = session.Draw(1, &vertex, {Vertex::Attr(0, 1), Vertex::Attr(1, 2), Vertex::Attr(2)});
    REQUIRE(pipeline);
    const Resolved inputs = Resolve(*pipeline, rate0, rate1);
    CHECK_IS(u32(inputs.bindings[0].inputRate), VK_VERTEX_INPUT_RATE_INSTANCE);
    CHECK_IS(inputs.bindings[0].divisor, rate0);
    CHECK_IS(inputs.bindings[1].divisor, rate1);
    CHECK_IS(u32(inputs.bindings[2].inputRate), VK_VERTEX_INPUT_RATE_VERTEX);
}
void StepRate() { StepRates(5, 7); }
void Divisor() {
    Session session(kRx580);
    Vertex vertex({Reported()});
    REQUIRE(session.Draw(1, &vertex, {Vertex::Attr(0, 1)}));
    CHECK(PublishedOnlyDefinedFormats());
}
void WithoutAttributes() {
    Session session;
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, &vertex, {});
    REQUIRE(pipeline);
    CHECK(Resolve(*pipeline).attributes.empty());
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 0);
}
void WithoutFetchShader() {
    Session session(kRx580);
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, &vertex, {}, false);
    REQUIRE(pipeline);
    CHECK(Resolve(*pipeline).attributes.empty());
}
void PreparationMatchesDraw() {
    Vertex vertex({Reported(), Good()});
    // A prepared V# is used only when the bytes read again are the same.
    CHECK(Same(vertex.Read(0), vertex.Read(0)));
    CHECK(Same(vertex.Read(1), vertex.Read(1)));
}
void NextPipeline() {
    Session session(kRx580);
    Vertex vertex({Reported()});
    REQUIRE(session.Draw(1, vertex));
    vertex.table[0] = Good();
    REQUIRE(session.Draw(2, vertex));
    std::scoped_lock lock{driver.mutex};
    REQUIRE(driver.pipelines.size() == 2);
    CHECK_IS(driver.pipelines[1][0].format, VK_FORMAT_R8G8B8A8_UNORM);
}

void EverySampler() {
    Session session;
    u32 wrong = 0, made = 0;
    for (u32 clamp = 0; clamp < 8; ++clamp) {
        for (u32 filter = 0; filter < 16; ++filter) {
            for (u32 mip = 0; mip < 3; ++mip) {
                auto sharp = Bytes(clamp | clamp << 3 | clamp << 6, 0);
                sharp.xy_mag_filter.Assign(AmdGpu::Filter(filter & 3));
                sharp.xy_min_filter.Assign(AmdGpu::Filter(filter >> 2));
                sharp.mip_filter.Assign(AmdGpu::MipFilter(mip));
                const auto read = ReadSampler(sharp);
                const auto info = Create(session, read);
                wrong += std::memcmp(&read, &sharp, sizeof(sharp)) != 0;
                wrong += info.magFilter != VkFilter(Vulkan::LiverpoolToVK::Filter(sharp.xy_mag_filter));
                wrong += info.mipmapMode != VkSamplerMipmapMode(Vulkan::LiverpoolToVK::MipFilter(sharp.mip_filter));
                ++made;
            }
        }
    }
    CHECK_IS(wrong, 0);
    CHECK_IS(made, 384);
}
void ReservedMip() {
    Session session;
    auto sharp = Bytes(0, u64{3} << 26);
    const auto read = ReadSampler(sharp);
    CHECK(read.mip_filter == AmdGpu::MipFilter::None);
    Create(session, read);
    CHECK_IS(Checks::Rejections(Kind::Sampler), 1);
}
void ReservedAniso() {
    Session session;
    for (u64 ratio = 5; ratio < 8; ++ratio) {
        auto sharp = Bytes(ratio << 9, u64{2} << 20 | u64{2} << 22); // anisotropic filters
        const auto read = ReadSampler(sharp);
        CHECK(read.max_aniso == AmdGpu::AnisoRatio::One);
        CHECK(Create(session, read).maxAnisotropy == 1.0f);
    }
}
void ReservedReduction() {
    // No renderer reads the field: a reserved value changes nothing and is not reported.
    Session session;
    const auto sharp = Bytes(u64{3} << 29, u64{1} << 20);
    const auto read = ReadSampler(sharp);
    CHECK(std::memcmp(&read, &sharp, sizeof(sharp)) == 0);
    CHECK_IS(Create(session, read).magFilter, VK_FILTER_LINEAR);
    CHECK_IS(Checks::Rejections(Kind::Sampler), 0);
}
void Address(u32 shift) {
    Session session;
    for (u32 mode = 0; mode < 8; ++mode) {
        const auto info = Create(session, ReadSampler(Bytes(u64{mode} << shift, 0)));
        const auto expected = VkSamplerAddressMode(Vulkan::LiverpoolToVK::ClampMode(AmdGpu::ClampMode(mode)));
        const auto received = shift == 0 ? info.addressModeU : shift == 3 ? info.addressModeV : info.addressModeW;
        CHECK_IS(received, expected);
    }
}
void AddressU() { Address(0); }
void AddressV() { Address(3); }
void AddressW() { Address(6); }
void NullSampler() {
    Session session;
    Checks::Reset();
    const auto read = ReadSampler(Bytes(0, 0));
    CHECK(!read);
    CHECK_IS(Create(session, read).addressModeU, VK_SAMPLER_ADDRESS_MODE_REPEAT);
    CHECK_IS(Checks::Rejections(Kind::Sampler), 0);
}
void HalfSampler() {
    Session session;
    Create(session, ReadSampler(Bytes(~u64{0}, 0)));
    Create(session, ReadSampler(Bytes(0, ~u64{0})));
    CHECK_IS(Checks::Rejections(Kind::Sampler), 2);
}
void AllOnesSampler() {
    Session session;
    const auto read = ReadSampler(Bytes(~u64{0}, ~u64{0}));
    CHECK(read.clamp_x == AmdGpu::ClampMode::MirrorOnceBorder); // valid fields stay
    CHECK(read.depth_compare_func == AmdGpu::DepthCompare::Always);
    const auto info = Create(session, read, 0, true);
    CHECK_IS(info.compareOp, VK_COMPARE_OP_ALWAYS);
    std::scoped_lock lock{driver.mutex};
    REQUIRE(driver.borders.size() == 1);
    CHECK(driver.borders[0] == (std::array<float, 4>{})); // no color table: transparent black, not a wild read
}
void DepthCompare() {
    Session session;
    for (u32 op = 0; op < 8; ++op) {
        const auto info = Create(session, ReadSampler(Bytes(u64{op} << 12, 0)), 0, true);
        CHECK_IS(info.compareOp, Vulkan::LiverpoolToVK::DepthCompare(AmdGpu::DepthCompare(op)));
    }
}
void Anisotropy() {
    Session session;
    const auto info = Create(session, ReadSampler(Bytes(u64{4} << 9, u64{3} << 20 | u64{3} << 22)));
    CHECK_IS(info.anisotropyEnable, 1);
    CHECK(info.maxAnisotropy == 16.0f);
}
void BorderColors() {
    Session session;
    const std::array<VkBorderColor, 3> expected{VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
                                                VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
    for (u64 type = 0; type < 3; ++type) {
        CHECK_IS(Create(session, ReadSampler(Bytes(0, type << 62))).borderColor, expected[type]);
    }
    // A custom color from the game's table: entry 1 is read, one past the mapped table is not.
    alignas(256) static float table[2][4] = {{0, 0, 0, 0}, {0.25f, 0.5f, 0.75f, 1.0f}};
    g_mapped_start = reinterpret_cast<std::uintptr_t>(table);
    g_mapped_size = sizeof(table);
    Create(session, ReadSampler(Bytes(0, u64{3} << 62 | u64{1} << 32)), g_mapped_start);
    Create(session, ReadSampler(Bytes(0, u64{3} << 62 | u64{2} << 32)), g_mapped_start);
    g_mapped_size = 0;
    std::scoped_lock lock{driver.mutex};
    REQUIRE(driver.borders.size() == 2);
    CHECK(driver.borders[0] == (std::array<float, 4>{0.25f, 0.5f, 0.75f, 1.0f}));
    CHECK(driver.borders[1] == (std::array<float, 4>{}));
}
void SamplerRecovery() {
    Session session;
    ReadSampler(Bytes(0, u64{3} << 26));
    const auto read = ReadSampler(Bytes(0, u64{2} << 26));
    CHECK(read.mip_filter == AmdGpu::MipFilter::Linear);
}
void SamplerKeptAfterError() {
    Session session;
    Create(session, ReadSampler(Bytes(0, u64{3} << 26)));
    CHECK_IS(Create(session, ReadSampler(Bytes(2, u64{2} << 26))).mipmapMode, VK_SAMPLER_MIPMAP_MODE_LINEAR);
}

// The V# table is read live: a command snapshot holds the commands, not what they point at.
void TableRewritten() {
    Session session;
    Vertex vertex({Good()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    vertex.table[0] = Vsharp(13, 7, 12);
    CHECK_IS(u32(Resolve(*pipeline).attributes[0].format), VK_FORMAT_R32G32B32_SFLOAT);
}
void WriteBetween(bool during_use) {
    Session session;
    Vertex vertex({Good()});
    const auto* pipeline = during_use ? session.Draw(1, vertex) : nullptr;
    std::barrier step{2};
    std::thread writer([&] {
        step.arrive_and_wait();
        vertex.table[0] = Reported();
        step.arrive_and_wait();
    });
    step.arrive_and_wait();
    step.arrive_and_wait();
    writer.join();
    if (!pipeline) {
        pipeline = session.Draw(1, vertex);
    }
    REQUIRE(pipeline);
    CHECK_IS(u32(Resolve(*pipeline).attributes[0].format), kNullFormat);
}
void WrittenBeforePreparation() { WriteBetween(false); }
void WrittenBeforeUse() { WriteBetween(true); }
void MemoryReused() {
    auto floats = Filled(0);
    const std::array<float, 4> ones{1.0f, 1.0f, 1.0f, 1.0f}; // vertex data where a descriptor was
    std::memcpy(&floats, ones.data(), sizeof(floats));
    Vertex vertex({floats});
    CHECK(Format(vertex.Read(0)) != 0);
}
void UserDataChanged() {
    Vertex vertex({Good()});
    const std::vector<AmdGpu::Buffer> other{Vsharp(13, 7, 12)};
    CHECK_IS(Format(vertex.Read(0)), VK_FORMAT_R8G8B8A8_UNORM);
    vertex.Point(other.data());
    CHECK_IS(Format(vertex.Read(0)), VK_FORMAT_R32G32B32_SFLOAT);
}
void ManyReaders() {
    Session session;
    Vertex vertex({Good(), Reported(), Filled(0xFF), Vsharp(13, 7, 12)});
    const auto* pipeline = session.Draw(1, vertex, 4);
    REQUIRE(pipeline);
    std::atomic<u32> wrong{0};
    std::vector<std::thread> threads;
    for (u32 t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (u32 i = 0; i < 2000; ++i) {
                const Resolved inputs = Resolve(*pipeline);
                wrong += u32(inputs.attributes[0].format) != VK_FORMAT_R8G8B8A8_UNORM;
                wrong += u32(inputs.attributes[1].format) != kNullFormat;
                wrong += u32(inputs.attributes[2].format) != kNullFormat;
                wrong += u32(inputs.attributes[3].format) != VK_FORMAT_R32G32B32_SFLOAT;
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    CHECK_IS(wrong.load(), 0);
    CHECK(Checks::Rejections(Kind::VertexBuffer) >= 16000);
}
void ParallelShaders() {
    Checks::Reset();
    std::atomic<u32> wrong{0};
    std::vector<std::thread> threads;
    for (u32 t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            Vertex vertex({Good()}, 0x9000 + t);
            for (u32 i = 0; i < 1000; ++i) {
                vertex.table[0] = i % 2 ? Good() : Reported();
                wrong += Format(vertex.Read(0)) != (i % 2 ? u32(VK_FORMAT_R8G8B8A8_UNORM) : kNullFormat);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    CHECK_IS(wrong.load(), 0);
    CHECK_IS(Checks::Rejections(Kind::VertexBuffer), 4000);
    CHECK_IS(Checks::Recoveries(), 4000);
}
void SingleThread() { Recovery(); }
void NoResidue() {
    Session session;
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    Resolve(*pipeline);
    vertex.table[0] = Good();
    const Resolved inputs = Resolve(*pipeline);
    CHECK_IS(inputs.attributes.size(), 1);
    CHECK(Same(inputs.buffers[0], Good()));
}
void BetweenSessions() {
    for (u32 i = 0; i < 3; ++i) {
        DrawSurvives(Reported(), kRx6600);
    }
    CHECK(driver.misuse.empty());
}
void EndWithRejectionPending() {
    {
        Session session;
        Vertex vertex({Reported()});
        const auto* pipeline = session.Draw(1, vertex);
        REQUIRE(pipeline);
        Resolve(*pipeline);
    }
    CHECK(driver.misuse.empty());
}
void RepeatedRejections() {
    Session session;
    Vertex vertex({Reported()});
    const auto* pipeline = session.Draw(1, vertex);
    REQUIRE(pipeline);
    size_t before = 0;
    {
        std::scoped_lock lock{driver.mutex};
        before = driver.live.size();
    }
    for (u32 i = 0; i < 20000; ++i) {
        Resolve(*pipeline);
    }
    std::scoped_lock lock{driver.mutex};
    CHECK_IS(driver.live.size(), before);
    CHECK_IS(driver.pipelines.size(), 1);
    CHECK(driver.misuse.empty());
}

void PipelineReused() {
    Session session;
    Vertex vertex({Good()});
    const auto* first = session.Draw(1, vertex);
    REQUIRE(first);
    vertex.table[0] = Reported();
    Resolve(*first);
    vertex.table[0] = Good();
    CHECK_IS(u32(Resolve(*first).attributes[0].format), VK_FORMAT_R8G8B8A8_UNORM);
    CHECK_IS(session.Published(), 1);
}
void NothingUndefinedPublished() {
    Session session(kRx580);
    Vertex vertex({Reported(), Filled(0), Filled(0xFF), Vsharp(0, 0), Vsharp(10, 0, 16, 4, 0x1000, 2)});
    REQUIRE(session.Draw(1, vertex, 5));
    CHECK(PublishedOnlyDefinedFormats());
}
void OneIdentityForInvalid() {
    // Shader permutations are keyed by what GetSharp returns: garbage must not make new ones.
    Vertex vertex({Reported(), Filled(0xFF), Vsharp(15, 0, 16, 9, 0x2000, 3)});
    CHECK(Same(vertex.Read(0), vertex.Read(1)));
    CHECK(Same(vertex.Read(0), vertex.Read(2)));
    CHECK(!vertex.Read(0));
}

// Informational: what the check adds to one descriptor read. Times are printed, never judged.
void Cost() {
    Vertex vertex({Good()});
    constexpr u32 reads = 2'000'000;
    const auto measure = [&] {
        u64 sum = 0;
        const auto start = std::chrono::steady_clock::now();
        for (u32 i = 0; i < reads; ++i) {
            vertex.table[0].num_records = 4 + (i & 1);
            sum += vertex.Read(0).num_records;
        }
        const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - start;
        CHECK_IS(sum, u64{reads} * 4 + reads / 2);
        return spent.count() / reads;
    };
    const double checked = measure();
    const double raw = [&] { // the same bytes behind the same user data pointer, without the renderer
        u64 sum = 0;
        const auto start = std::chrono::steady_clock::now();
        for (u32 i = 0; i < reads; ++i) {
            vertex.table[0].num_records = 4 + (i & 1);
            const AmdGpu::Buffer* table = nullptr;
            std::memcpy(&table, const_cast<const u32*>(vertex.user_data.data()), sizeof(table));
            std::atomic_signal_fence(std::memory_order_seq_cst);
            sum += table->num_records;
        }
        const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - start;
        CHECK_IS(sum, u64{reads} * 4 + reads / 2);
        return spent.count() / reads;
    }();
    // Another shader's attribute stays rejected for the rest of the session.
    Vertex other({Reported()}, 0xBAD);
    other.Read(0);
    const double beside_rejection = measure();
    std::printf("  one vertex descriptor read: %.1f ns, %.1f ns with another one rejected, %.1f ns for the bare memory read\n",
                checked, beside_rejection, raw);
}

#include "bugreports02_regressions.h"
#include "bugreports02_identity.h"
#include "bugreports02_memory.h"

// A scenario starts with empty guest memory and an unused driver.
template <void (*run)()> void Fresh() {
    GuestMemory::Clear();
    driver.Reset(kRx6600);
    gl_driver = {};
    Checks::Reset();
    run();
}

constexpr fixture::Scenario kScenarios[] = {
    {1, "the reported data_format 15 and num_format 7", Fresh<Exact>},
    {2, "CUSA10602 1.00 on the simulated RX 6600", Fresh<PlayersBuild>},
    {3, "the player's path: dynamic vertex input, nothing prepared", Fresh<PlayersConfiguration>},
    {4, "pipelines built on demand", Fresh<OnDemand>},
    {5, "no workers: every descriptor is read by the drawing thread", Fresh<ScannerWithoutWorkers>},
    {6, "with dynamic vertex input", Fresh<DynamicInput>},
    {7, "without dynamic vertex input", Fresh<StaticInput>},
    {8, "invalid while the pipeline is prepared", Fresh<EarlyPreparation>},
    {9, "converted by another thread than the one that built the pipeline", Fresh<OnAnotherThread>},
    {10, "a valid descriptor after an invalid one", Fresh<Recovery>},
    {11, "data format 0", Fresh<FormatZero>},
    {12, "data format 15", Fresh<Format15>},
    {13, "the value before 15", Fresh<Before15>},
    {14, "the value after 15", Fresh<After15>},
    {15, "float number formats", Fresh<FloatNumbers>},
    {16, "reserved number formats", Fresh<ReservedNumbers>},
    {17, "every format a V# can hold", Fresh<EveryVsharpFormat>},
    {18, "every value the internal conversion can receive", Fresh<EveryInternalValue>},
    {19, "valid formats are unchanged", Fresh<ValidFormatsUnchanged>},
    {20, "remapped formats are unchanged", Fresh<RemapsUnchanged>},
    {21, "color targets", Fresh<ColorTargets>},
    {22, "texture formats", Fresh<Textures>},
    {23, "vertex buffers", Fresh<VertexBuffers>},
    {24, "formatted buffers", Fresh<FormattedBuffers>},
    {25, "depth targets", Fresh<DepthTargets>},
    {26, "a zeroed descriptor", Fresh<Zeroed>},
    {27, "a descriptor of 0xFF bytes", Fresh<AllOnes>},
    {28, "a partly written descriptor", Fresh<PartlyWritten>},
    {29, "a null address", Fresh<NullAddress>},
    {30, "an address nothing is mapped at", Fresh<UnmappedAddress>},
    {31, "a stream that ends past its memory", Fresh<PartlyMapped>},
    {32, "at the end of the GPU address space", Fresh<AddressLimit>},
    {33, "an address beyond it", Fresh<AddressOverflow>},
    {34, "a size beyond it", Fresh<SizeOverflow>},
    {35, "record counts", Fresh<RecordCounts>},
    {36, "strides", Fresh<Strides>},
    {37, "another kind of descriptor", Fresh<OtherDescriptorType>},
    {38, "rewritten after it was read", Fresh<ChangedAfterRead>},
    {39, "what is converted is what is bound", Fresh<ConsistentUse>},
    {40, "memory reused with other contents", Fresh<Reused>},
    {41, "one valid attribute", Fresh<ValidAttribute>},
    {42, "an invalid attribute at each location", Fresh<InvalidAttribute>},
    {43, "several attributes, one invalid", Fresh<SeveralWithOneInvalid>},
    {44, "several bindings", Fresh<ManyBindings>},
    {45, "a missing binding", Fresh<MissingBinding>},
    {46, "step rates", Fresh<StepRate>},
    {47, "instance divisor in a static pipeline", Fresh<Divisor>},
    {48, "a fetch shader with attributes", Fresh<WithAttributes>},
    {49, "a fetch shader without attributes", Fresh<WithoutAttributes>},
    {50, "no fetch shader", Fresh<WithoutFetchShader>},
    {51, "invalid only while the draw is prepared", Fresh<InvalidDuringPreparation>},
    {52, "invalid while drawing", Fresh<InvalidDuringDrawing>},
    {53, "an attribute invalid for some frames", Fresh<TemporarilyInvalid>},
    {54, "a prepared descriptor equals the one read at the draw", Fresh<PreparationMatchesDraw>},
    {55, "a valid pipeline after a rejection", Fresh<NextPipeline>},
    {56, "every valid filter and clamp mode", Fresh<EverySampler>},
    {57, "a reserved mip filter", Fresh<ReservedMip>},
    {58, "a reserved anisotropy ratio", Fresh<ReservedAniso>},
    {59, "a reserved filter mode", Fresh<ReservedReduction>},
    {60, "address mode U", Fresh<AddressU>},
    {61, "address mode V", Fresh<AddressV>},
    {62, "address mode W", Fresh<AddressW>},
    {63, "a null sampler", Fresh<NullSampler>},
    {64, "a partly written sampler", Fresh<HalfSampler>},
    {65, "a sampler of 0xFF bytes", Fresh<AllOnesSampler>},
    {66, "depth compare", Fresh<DepthCompare>},
    {67, "anisotropy", Fresh<Anisotropy>},
    {68, "border colors", Fresh<BorderColors>},
    {69, "recovery after an invalid sampler", Fresh<SamplerRecovery>},
    {70, "a valid sampler after an error", Fresh<SamplerKeptAfterError>},
    {71, "command memory overwritten after submission", Fresh<CommandsChangedAfterSubmission>},
    {72, "two frames through the same command memory", Fresh<SnapshotKeepsCommands>},
    {73, "an indirect descriptor table rewritten after submission", Fresh<TableRewritten>},
    {74, "written before preparation", Fresh<WrittenBeforePreparation>},
    {75, "written before use", Fresh<WrittenBeforeUse>},
    {76, "vertex data where a descriptor was", Fresh<MemoryReused>},
    {77, "user data changed", Fresh<UserDataChanged>},
    {78, "indirect table changed", Fresh<TableReplaced>},
    {79, "concurrent reads of several attributes", Fresh<ManyReaders>},
    {80, "parallel shaders, rejected and recovered", Fresh<ParallelShaders>},
    {81, "one thread", Fresh<SingleThread>},
    {82, "nothing left from the previous draw", Fresh<NoResidue>},
    {83, "consecutive sessions", Fresh<BetweenSessions>},
    {84, "the end with a rejection pending", Fresh<EndWithRejectionPending>},
    {85, "recovery under a guest that keeps writing", Fresh<RecoveryWithoutDeadlock>},
    {86, "repeated rejections do not grow anything", Fresh<RepeatedRejections>},
    {87, "the renderer ends with rejected draws queued", Fresh<NothingUsedAfterItsEnd>},
    {88, "what is bound is what the pipeline was built from", Fresh<SnapshotMatchesBinding>},
    {89, "valid replaced by invalid", Fresh<ValidThenInvalid>},
    {90, "invalid replaced by valid", Fresh<InvalidThenValid>},
    {91, "no save", Fresh<WithoutSave>},
    {92, "a new save", Fresh<NewSave>},
    {93, "an existing save", Fresh<ExistingSave>},
    {94, "a save's thumbnail", Fresh<ValidThumbnail>},
    {95, "an old black thumbnail", Fresh<BlackThumbnail>},
    {96, "no thumbnail", Fresh<WithoutThumbnail>},
    {97, "an invalid thumbnail descriptor", Fresh<InvalidThumbnail>},
    {98, "save data that ends early", Fresh<IncompleteSaveData>},
    {99, "several slots", Fresh<SeveralSlots>},
    {100, "consecutive read mounts", Fresh<ConsecutiveReadMounts>},
    {101, "a save mounted while frames are drawn", Fresh<LateMount>},
    {102, "the title takes over the opening's memory", Fresh<OpeningToTitle>},
    {103, "the added Exit Game row beside a broken draw", Fresh<AddedTitleRow>},
    {104, "Xbox icon texture beside a broken draw", Fresh<XboxIcons>},
    {105, "PlayStation icon texture beside a broken draw", Fresh<PlayStationIcons>},
    {106, "intro skipped: the broken frame is the first", Fresh<SkippedIntro>},
    {107, "intro played: the broken frame follows hundreds", Fresh<PlayedIntro>},
    {108, "Japanese Menu Buttons: the other glyph, then back", Fresh<SwappedButtonPrompts>},
    {109, "the save files are untouched", Fresh<SavesUntouched>},
    {110, "a fatal graphics error keeps complete saves", Fresh<FatalGraphicsKeepsSaves>},
    {111, "CUSA19610 1.00", Fresh<OnBuild<0>>},
    {112, "CUSA19610 1.01", Fresh<OnBuild<1>>},
    {113, "CUSA19610 1.02", Fresh<OnBuild<2>>},
    {114, "CUSA19620 1.00", Fresh<OnBuild<3>>},
    {115, "CUSA19620 1.01", Fresh<OnBuild<4>>},
    {116, "CUSA10602 1.00", Fresh<OnBuild<5>>},
    {117, "CUSA10602 1.03", Fresh<OnBuild<6>>},
    {118, "CUSA10602 1.04", Fresh<OnBuild<7>>},
    {119, "CUSA18093 1.00", Fresh<OnBuild<8>>},
    {120, "the alternate European 1.01", Fresh<OnBuild<9>>},
    {121, "a canonical variant", Fresh<OnBuild<10>>},
    {122, "simulated RX 6600", Fresh<OnGpu<kRx6600>>},
    {123, "simulated RX 580", Fresh<OnGpu<kRx580>>},
    {124, "simulated integrated Radeon", Fresh<OnGpu<kRadeonIgpu>>},
    {125, "simulated NVIDIA RTX", Fresh<OnGpu<kGeForce>>},
    {126, "simulated Intel", Fresh<OnGpu<kIntel>>},
    {127, "simulated RADV", Fresh<OnGpu<kRadv>>},
    {128, "simulated Steam Deck", Fresh<OnGpu<kSteamDeck>>},
    {129, "Vulkan", Fresh<OnVulkan>},
    {130, "OpenGL", Fresh<OnOpenGl>},
    {131, "OpenGL ES as ANGLE runs it on Direct3D 11", Fresh<OnOpenGlEs>},
    {132, "Native", Fresh<AtNative>},
    {133, "4K", Fresh<At4K>},
    {134, "True Ultrawide", Fresh<AtUltrawide>},
    {135, "True Aspect Ratio", Fresh<AtTrueAspect>},
    {136, "a valid pipeline is reused after an error", Fresh<PipelineReused>},
    {137, "no undefined format reaches the driver", Fresh<NothingUndefinedPublished>},
    {138, "no undefined format is stored", Fresh<NothingInvalidStored>},
    {139, "recreated once the descriptor is correct", Fresh<RecreatedOnceCorrect>},
    {140, "invalid descriptors have one identity", Fresh<OneIdentityForInvalid>},
    {141, "earlier stored entries stay", Fresh<EarlierEntryKept>},
    {142, "the same failure in every session", Fresh<SameFailureSameStore>},
    {143, "no invalid handles", Fresh<NoStaleHandles>},
    {144, "no lasting fallback in the store", Fresh<NoLastingFallback>},
    {145, "a clean end after a recovered failure", Fresh<CleanEnd>},
    {146, "the log names the origin", Fresh<Origin>},
    {147, "the log holds raw and converted values", Fresh<RawValues>},
    {148, "the log names the thread", Fresh<ThreadNamed>},
    {149, "repeated messages are limited", Fresh<Limit>},
    {150, "a sanitized report keeps the diagnostics", Fresh<Sanitized>},
    {151, "counterproof: the fatal conversion of the report returns", Fresh<FatalReturns>},
    {152, "counterproof: 15 is accepted silently", Fresh<AcceptedSilently>},
    {153, "counterproof: an arbitrary format for an invalid one", Fresh<ArbitraryFormat>},
    {154, "counterproof: an undefined format is published", Fresh<UndefinedPublished>},
    {155, "counterproof: a vertex buffer's number format unchecked", Fresh<ConversionUnchecked>},
    {156, "counterproof: sampler validation is skipped", Fresh<SamplerUnchecked>},
    {157, "counterproof: formatted buffer validation is skipped", Fresh<FormattedUnchecked>},
    {158, "counterproof: color target validation is skipped", Fresh<ColorUnchecked>},
    {159, "counterproof: a copy is checked, the original used", Fresh<CheckedCopyOnly>},
    {160, "counterproof: an invalid pipeline is published", Fresh<InvalidPublished>},
    {161, "counterproof: an invalid pipeline is stored", Fresh<InvalidStored>},
    {162, "counterproof: a valid pipeline is dropped after another error", Fresh<ValidDiscarded>},
    {163, "counterproof: a stream never recovers", Fresh<NeverRecovers>},
    {164, "counterproof: the geometry is lost for good", Fresh<DrawLostForGood>},
    {165, "counterproof: the border color is read out of bounds", Fresh<BorderUnchecked>},
    {166, "counterproof: an endless recovery", Fresh<EndlessRecovery>},
    {167, "counterproof: AMD only", Fresh<AmdOnly>},
    {168, "counterproof: the Japanese edition only", Fresh<JapanOnly>},
    {169, "counterproof: leaked handles", Fresh<LeakedHandles>},
    {170, "counterproof: a silent rejection", Fresh<SilentRejection>},
    {171, "counterproof: endless warnings", Fresh<EndlessWarnings>},
    {172, "counterproof: a personal path in the report", Fresh<PathExposed>},
    {173, "counterproof: a save changed by the failure", Fresh<SaveAltered>},
    {174, "counterproof: features switched off to hide it", Fresh<FeaturesOff>},
    {175, "counterproof: a reserved anisotropy ratio reaches the sampler", Fresh<ReservedAnisoUsed>},
    {176, "every formatted pair lowers without stopping", Fresh<EveryFormattedPair>},
    {177, "every texture format pair has its number conversion or is null", Fresh<EveryTextureConversion>},
    {178, "cost of the check per descriptor read", Fresh<Cost>},
    {179, "positions stay beside an invalid stream", Fresh<Preserved<0>>},
    {180, "texture coordinates stay", Fresh<Preserved<1>>},
    {181, "colors and normals stay", Fresh<PreservedColors>},
    {182, "an invalid stream inside a shared vertex buffer", Fresh<SharedBuffer>},
    {183, "the next draw of the command buffer is clean", Fresh<NextDrawClean>},
    {184, "legitimate null and unused attributes", Fresh<LegitimateNull>},
    {185, "geometry is back at the first valid draw", Fresh<FirstNextValidDraw>},
    {186, "a texture is back after an invalid one", Fresh<TextureRecovered>},
    {187, "a color target is back after a rejection", Fresh<TargetRecovered>},
    {188, "a sampler is back after a reserved one", Fresh<SamplerRecovered>},
    {189, "every valid stream, dynamic vertex input", Fresh<EveryValidDynamic>},
    {190, "every valid stream, static vertex input", Fresh<EveryValidStatic>},
    {191, "the parameters the driver receives", Fresh<FinalParameters>},
    {192, "pipeline and shader identity of valid descriptors", Fresh<IdentityKept>},
    {193, "the log without workers names no scanner", Fresh<LogWithoutWorkers>},
    {194, "the log with workers names what started", Fresh<LogWithWorkers>},
    {195, "no defect and no switch in the correct program", Fresh<NoDefectHere>},
    {196, "defective and correct processes at once", Fresh<DefectsApart>},
    {197, "defects leave nothing for the next run", Fresh<DefectsForgotten>},
    {198, "valid descriptors take no lock", Fresh<NoLockOnValid>},
    {199, "diagnostics stay short under many failures", Fresh<ManyFailures>},
    {200, "the player's profile, from the opening to the next session", Fresh<PlayersProfile>},
    {201, "a stored entry is not lost to a virus scanner", Fresh<StoreBesideScanner>},
    {202, "the shader once shared by formats that need different code", Fresh<SharedByMistake>},
    {203, "Float, then Uscaled", Fresh<FloatAndUscaled<0, 1>>},
    {204, "Uscaled, then Float", Fresh<FloatAndUscaled<1, 0>>},
    {205, "Float, Uscaled and Float again", Fresh<FloatAndUscaled<0, 1, 0>>},
    {206, "Uscaled, Float and Uscaled again", Fresh<FloatAndUscaled<1, 0, 1>>},
    {207, "one guest shader, different conversions", Fresh<DifferentConversions>},
    {208, "one guest shader, equivalent conversions", Fresh<EquivalentConversions>},
    {209, "one attribute of several changes its format", Fresh<OneAttributeChanged>},
    {210, "several attributes of different formats", Fresh<ManyAttributes>},
    {211, "Float keeps its numbers", Fresh<Numbers<kFloat>>},
    {212, "Uscaled becomes the same number as a float", Fresh<Numbers<kUscaled>>},
    {213, "Sscaled becomes the same number as a float", Fresh<Numbers<kSscaled>>},
    {214, "Unorm goes from 0 to 1", Fresh<Numbers<kUnorm>>},
    {215, "Snorm goes from -1 to 1", Fresh<Numbers<kSnorm>>},
    {216, "Uint stays an integer", Fresh<Numbers<kUint>>},
    {217, "Sint stays a signed integer", Fresh<Numbers<kSint>>},
    {218, "SnormNz and 32 bit Unorm", Fresh<SpecialConversions>},
    {219, "the smallest and the largest value", Fresh<Limits>},
    {220, "negative values", Fresh<SignedValues>},
    {221, "fractions", Fresh<Fractions>},
    {222, "precision and rounding", Fresh<Rounding>},
    {223, "infinities, NaN, subnormal numbers and minus zero", Fresh<SpecialFloats>},
    {224, "formats of 8 bits", Fresh<Widths<8>>},
    {225, "formats of 16 bits", Fresh<Widths<16>>},
    {226, "formats of 32 bits", Fresh<Widths<32>>},
    {227, "packed formats", Fresh<Packed>},
    {228, "component selectors", Fresh<Swizzles>},
    {229, "constant attributes", Fresh<ConstantAttributes>},
    {230, "absent and unused attributes", Fresh<AbsentAttributes>},
    {231, "different code has different specializations", Fresh<DifferentCodeDifferentSpecialization>},
    {232, "equal code has one specialization", Fresh<EqualCodeEqualSpecialization>},
    {233, "equality agrees with the stored bytes and the hash", Fresh<EqualityAndHash>},
    {234, "a change of what the code depends on", Fresh<RelevantChanges>},
    {235, "a change of what the code does not depend on", Fresh<IrrelevantChanges>},
    {236, "another guest address, the same specialization", Fresh<OtherAddress>},
    {237, "other contents, the same format", Fresh<OtherContents>},
    {238, "identity in memory of FF", Fresh<InFilledMemory<0xFF>>},
    {239, "identity in memory of AA and of 55", Fresh<InFilledMemory<0xAA, 0x55>>},
    {240, "identity in zeroed and in pseudorandom memory", Fresh<InClearAndRandomMemory>},
    {241, "a specialization copied and moved", Fresh<SpecializationCopies>},
    {242, "a specialization stored and restored", Fresh<SpecializationStoredAndRestored>},
    {243, "the same stored identity on Windows and Linux", Fresh<SameOnBothPlatforms>},
    {244, "the order of the attributes", Fresh<AttributeOrder>},
    {245, "equal hashes, different pipelines", Fresh<HashCollisions>},
    {246, "dynamic vertex input, Float", Fresh<VertexInput<kRx6600, kFloat>>},
    {247, "dynamic vertex input, Uscaled", Fresh<VertexInput<kRx6600, kUscaled>>},
    {248, "static vertex input, Float", Fresh<VertexInput<kRx580, kFloat>>},
    {249, "static vertex input, Uscaled", Fresh<VertexInput<kRx580, kUscaled>>},
    {250, "the pipeline's vertex inputs", Fresh<VertexInputsOfThePipeline>},
    {251, "the draw's vertex buffers", Fresh<VertexBuffersOfTheDraw>},
    {252, "prepared draws", Fresh<PreparedDraws>},
    {253, "direct draws, instanced and indexed", Fresh<DirectDraws>},
    {254, "a pipeline is made with its own shader", Fresh<PipelineHasItsShader>},
    {255, "a pipeline is reused by equivalent formats", Fresh<PipelineOfEquivalentFormats>},
    {256, "an incompatible pipeline is refused", Fresh<IncompatiblePipelineRefused>},
    {257, "shaders and their metadata agree", Fresh<OnBothInputs<EmptyStore>>},
    {258, "the operations of the generated code", Fresh<GeneratedOperations>},
    {259, "the same numbers after an invalid descriptor", Fresh<AfterInvalidDescriptor>},
    {260, "the next draw of the command buffer keeps its format", Fresh<NextDrawKeepsItsFormat>},
    {261, "OpenGL, Float", Fresh<OnGl<false, kFloat, kUnorm, kSnorm>>},
    {262, "OpenGL, Uscaled", Fresh<OnGl<false, kUscaled, kUint>>},
    {263, "OpenGL, Sscaled", Fresh<OnGl<false, kSscaled, kSint, kSnormNz>>},
    {264, "OpenGL, formats in turn", Fresh<GlAlternating>},
    {265, "the OpenGL renderer's shader cache", Fresh<GlShaderCache>},
    {266, "the OpenGL renderer's draws", Fresh<GlRasterizer>},
    {267, "the attributes set up in OpenGL", Fresh<GlAttributes>},
    {268, "OpenGL ES, what ANGLE runs on Direct3D 11", Fresh<OnGl<true, kUnorm, kSnorm, kUscaled, kSscaled, kUint, kSint, kSnormNz, kFloat>>},
    {269, "the same numbers on every backend", Fresh<BackendParity>},
    {270, "OpenGL reuses a program with its specialization", Fresh<GlReuse>},
    {271, "an empty pipeline store", Fresh<OnBothInputs<FirstSession>>},
    {272, "a valid pipeline store", Fresh<OnBothInputs<ExistingStore>>},
    {273, "a store made with Float", Fresh<OnBothInputs<StoreMadeWithFloat>>},
    {274, "a store made with Uscaled", Fresh<OnBothInputs<StoreMadeWithUscaled>>},
    {275, "a new session with another format", Fresh<OnBothInputs<SessionWithOtherFormat>>},
    {276, "a new session with an equivalent format", Fresh<OnBothInputs<SessionWithEquivalentFormat>>},
    {277, "an earlier version's entry that may be the wrong shader", Fresh<OnBothInputs<OldAmbiguousEntry>>},
    {278, "an earlier version's entry that is certainly right", Fresh<OnBothInputs<OldValidEntry>>},
    {279, "incompatible metadata", Fresh<OnBothInputs<IncompatibleMetadata>>},
    {280, "an incompatible pipeline binary", Fresh<IncompatibleBinary>},
    {281, "a store damaged in part", Fresh<OnBothInputs<PartlyDamagedStore>>},
    {282, "entries that cannot be written", Fresh<OnBothInputs<UnwritableEntries>>},
    {283, "an open file is replaced, and never awaited while drawing", Fresh<OpenFiles>},
    {284, "a profile locked for one session", Fresh<LockedProfile>},
    {285, "the store is whole after that session", Fresh<RecoveredWithoutLoss>},
    {286, "only what may be wrong is made again", Fresh<OnBothInputs<InvalidationInScope>>},
    {287, "a store in a long path", Fresh<LongFolder>},
    {288, "a store in a Unicode path", Fresh<UnicodeFolder>},
    {289, "two sessions in a row", Fresh<OnBothInputs<TwoSessions>>},
    {290, "three sessions with formats in turn", Fresh<OnBothInputs<ThreeSessions>>},
    {291, "a descriptor changed during the compilation", Fresh<DescriptorChangedDuringCompile>},
    {292, "Float becomes Uscaled during the compilation", Fresh<FloatToUscaledDuringCompile>},
    {293, "Uscaled becomes Float during the compilation", Fresh<UscaledToFloatDuringCompile>},
    {294, "the specialization is taken before the change", Fresh<CapturedBeforeTheChange>},
    {295, "distinct variants compiled in parallel", Fresh<DistinctInParallel>},
    {296, "equivalent variants compiled in parallel", Fresh<EquivalentInParallel>},
    {297, "shaders are filed under the right key", Fresh<FiledUnderItsKey>},
    {298, "nothing is left over", Fresh<NothingLeftOver>},
    {299, "no deadlock between formats", Fresh<NoDeadlockBetweenFormats>},
    {300, "the end with compilations pending", Fresh<EndWithPendingCompiles>},
    {301, "formats on the nine supported builds", Fresh<NineBuilds>},
    {302, "one store for the packagings of a title", Fresh<OtherPackagings>},
    {303, "formats on the simulated RX 6600", Fresh<FormatsOnGpus<kRx6600>>},
    {304, "formats on the simulated RX 580", Fresh<FormatsOnGpus<kRx580>>},
    {305, "formats on the simulated integrated Radeon", Fresh<FormatsOnGpus<kRadeonIgpu>>},
    {306, "formats on the simulated NVIDIA", Fresh<FormatsOnGpus<kGeForce>>},
    {307, "formats on the simulated Intel", Fresh<FormatsOnGpus<kIntel>>},
    {308, "formats on the simulated RADV and Steam Deck", Fresh<FormatsOnGpus<kRadv, kSteamDeck>>},
    {309, "no more variants than pieces of code", Fresh<NoNeedlessVariants>},
    {310, "cost of the conversion in the specialization", Fresh<CostOfTheConversion>},
    {311, "counterproof: Float and Uscaled share a shader again", Fresh<SharingReturns>},
    {312, "counterproof: the conversion is left out of the specialization", Fresh<ConversionLeftOut>},
    {313, "counterproof: the number class alone", Fresh<OnlyTheClass>},
    {314, "counterproof: a Float shader for Uscaled", Fresh<FloatShaderForUscaled>},
    {315, "counterproof: an Uscaled shader for Float", Fresh<UscaledShaderForFloat>},
    {316, "counterproof: Uscaled read as Unorm", Fresh<UscaledAsUnorm>},
    {317, "counterproof: Sscaled read as Snorm", Fresh<SscaledAsSnorm>},
    {318, "counterproof: the sign is ignored", Fresh<SignIgnored>},
    {319, "counterproof: a wrong operation in the shader", Fresh<WrongOperation>},
    {320, "counterproof: a shader filed under another key", Fresh<FiledUnderAnotherKey>},
    {321, "counterproof: a field left out of the equality", Fresh<FieldLeftOutOfEquality>},
    {322, "counterproof: a field left out of the specialization", Fresh<FieldLeftOutOfSpecialization>},
    {323, "counterproof: padding in the identity", Fresh<PaddingInTheIdentity>},
    {324, "counterproof: a guest address in the identity", Fresh<AddressInTheIdentity>},
    {325, "counterproof: ambiguous metadata of an earlier version is trusted", Fresh<OldMetadataTrusted>},
    {326, "counterproof: the pipeline of another permutation", Fresh<PipelineOfAnotherPermutation>},
    {327, "counterproof: the whole store is invalidated", Fresh<WholeStoreInvalidated>},
    {328, "counterproof: the descriptor is read again after the compilation", Fresh<ReadTwice>},
    {329, "counterproof: Vulkan and OpenGL differ", Fresh<BackendsDiffer>},
    {330, "counterproof: needless variants", Fresh<NeedlessVariants>},
    {331, "counterproof: the real graphics driver is out of reach", Fresh<RealDriverRefused>},
    {332, "device memory takes room only where it is used", Fresh<MemoryOnDemand>},
    {333, "the same bytes through mapped, unmapped and sparse memory", Fresh<BytesSurvive>},
    {334, "no memory is left between sessions", Fresh<NoMemoryLeft>},
    {335, "a session ends with its simulated device memory", Fresh<DeviceMemoryEnds>},
    {336, "no handle is left between sessions", Fresh<NoHandleLeft>},
    {337, "another process gets what no session uses", Fresh<BlocksGivenBack>},
    {338, "counterproof: memory and handles left by every session", Fresh<LeaksAreFound>},
    {339, "the whole program within two gigabytes", Fresh<WithinTwoGigabytes>},
};

#ifdef _WIN32
/// Where an unexpected crash happened, as offsets into this program for llvm-symbolizer.
LONG WINAPI NameCrash(EXCEPTION_POINTERS* fault) {
    const u64 base = u64(GetModuleHandleW(nullptr));
    std::printf("\nUNEXPECTED CRASH %08lx at address %llx, thread %lu:", fault->ExceptionRecord->ExceptionCode,
                fault->ExceptionRecord->NumberParameters > 1 ? fault->ExceptionRecord->ExceptionInformation[1] : 0, GetCurrentThreadId());
    CONTEXT at = *fault->ContextRecord;
    for (u32 frame = 0; frame < 32 && at.Rip; ++frame) {
        std::printf(" %llx", at.Rip - base);
        DWORD64 image = 0, establisher = 0;
        void* data = nullptr;
        const auto* function = RtlLookupFunctionEntry(at.Rip, &image, nullptr);
        if (!function) {
            break;
        }
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, at.Rip, const_cast<PRUNTIME_FUNCTION>(function), &at, &data, &establisher, nullptr);
    }
    std::printf("\n");
    std::fflush(stdout);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(NameCrash);
    // The renderer's background threads must run on a busy computer too, or the waits for them end first.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif
    g_program = fs::absolute(argv[0]).string();
    if (argc > 2 && std::string_view(argv[1]) == "--defect") {
        if constexpr (!kDefective) {
            std::printf("no defects in this program\n");
            return 2;
        } else {
            std::setvbuf(stdout, nullptr, _IONBF, 0);
            SetDefect(std::atoi(argv[2]));
            argc -= 2;
            argv += 2;
        }
    }
    if (argc >= 3 && std::string_view(argv[1]) == "--child") {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::_Exit(ChildMain(argv[2], argc > 3 ? argv[3] : nullptr));
    }
    int code = 0;
    if (argc == 3 && std::string_view(argv[1]) == "--shuffle") {
        // All scenarios in another order, so that none depends on what ran before it.
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::vector<fixture::Scenario> shuffled(std::begin(kScenarios), std::end(kScenarios));
        std::ranges::shuffle(shuffled, std::mt19937{u32(std::strtoul(argv[2], nullptr, 10))});
        code = fixture::RunScenarios("bugreports02", shuffled);
    } else {
        code = fixture::RunAnnounced<kScenarios>("bugreports02", argc, argv);
    }
    std::fflush(stdout);
    std::_Exit(code);
}
