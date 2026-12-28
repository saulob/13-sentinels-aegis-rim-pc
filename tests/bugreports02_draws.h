// Report 13S-V7K86M: guest shaders, descriptors and command buffers in simulated guest memory, drawn by the renderer's
// own command processor and rasterizers. The last link is simulated: a Vulkan driver or a table of OpenGL functions.
#pragma once

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "announced.h"
#include "bugreports02_driver.h"

#include "video_core/amdgpu/guest_descriptor.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/amdgpu/pm4_opcodes.h"
#include "video_core/amdgpu/regs.h"
#include "video_core/amdgpu/resource.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace {

// Allocates simulated guest memory; Clear() starts a new scenario.
class GuestMemory {
public:
    static void Clear() {
        if (!guest::Reserve()) {
            std::printf("FAIL: the simulated guest memory could not be reserved\n");
            std::exit(3);
        }
        std::memset(reinterpret_cast<void*>(guest::kArena), 0, used);
        used = 0;
    }
    template <typename T = u8>
    static T* Take(u64 count, u64 alignment = 256) {
        used = (used + alignment - 1) & ~(alignment - 1);
        T* at = reinterpret_cast<T*>(guest::kArena + used);
        used += count * sizeof(T);
        if (used > guest::kSize) {
            std::printf("FAIL: the simulated guest memory is full\n");
            std::exit(3);
        }
        return at;
    }
    static u64 Address(const void* at) { return reinterpret_cast<u64>(at); }

private:
    inline static u64 used = 0;
};

// A compiled guest shader as the game's memory holds it, with the "OrbShdr" record the renderer finds it by.
u64 WriteShader(const std::vector<u32>& code, u64 hash) {
    auto* memory = GuestMemory::Take<u32>(code.size() + 16);
    std::ranges::copy(code, memory);
    AmdGpu::BinaryInfo info{};
    info.signature = AmdGpu::BinaryInfo::signature_ref;
    info.length = u32(code.size() * sizeof(u32));
    info.shader_hash = hash;
    std::memcpy(memory + code.size(), &info, sizeof(info));
    return GuestMemory::Address(memory);
}

struct FetchInput {
    u8 rate = 0;                         // the VGPR indexing it: 0 vertex, 1 and 2 step rates, 3 instance
    u8 offset = 0;                       // of the load instruction
    u8 data_format = 0, num_format = 0; // a typed load's own format
};

// s_load_dwordx4 and buffer_load_format_xyzw for each input, in the shape the game's fetch shaders have.
u32* WriteFetch(const std::vector<FetchInput>& inputs) {
    std::vector<u32> code;
    for (u32 i = 0; i < inputs.size(); ++i) {
        const auto& input = inputs[i];
        code.push_back(0xC0000000 | 2 << 22 | 8 << 15 | 1 << 9 | 1 << 8 | i * 4);
        code.push_back(0xBF8C0000);
        if (input.data_format) {
            code.push_back(0xE8000000 | u32(input.num_format) << 23 | u32(input.data_format) << 19 | 3 << 16 | 1 << 13 | input.offset);
        } else {
            code.push_back(0xE0000000 | 3 << 18 | 1 << 13 | input.offset);
        }
        code.push_back(128u << 24 | 2 << 16 | (4 + i * 4) << 8 | input.rate);
    }
    code.push_back(0xBF8C0000);
    code.push_back(0xBE802000); // s_setpc_b64 s[0:1]
    auto* memory = GuestMemory::Take<u32>(code.size());
    std::ranges::copy(code, memory);
    return memory;
}
u64 WriteVertexShader(u32 inputs, u64 hash) {
    std::vector<u32> code{0xBE802100}; // s_swappc_b64 s[0:1], s[0:1]
    for (u32 i = 0; i < std::max(inputs, 1u); ++i) {
        const u32 v = 4 + i * 4;
        code.push_back(i == 0 ? 0xF80008CF : 0xF800000F | (31 + i) << 4); // position, then a parameter each
        code.push_back(v | (v + 1) << 8 | (v + 2) << 16 | (v + 3) << 24);
    }
    code.push_back(0xBF810000);
    return WriteShader(code, hash);
}
u64 WritePixelShader(bool textured, u64 hash) {
    if (textured) {
        return WriteShader({0xF0800F00, 0x00400000, 0xBF8C0000, 0xF800180F, 0x03020100, 0xBF810000}, hash);
    }
    return WriteShader({0x7E0002F2, 0xF800180F, 0x00000000, 0xBF810000}, hash);
}

AmdGpu::Buffer Sharp(const void* data, u32 data_format, u32 num_format, u32 stride, u32 records) {
    AmdGpu::Buffer buffer{};
    buffer.base_address = GuestMemory::Address(data);
    buffer.stride = stride;
    buffer.num_records = records;
    buffer.dst_sel_x = 4;
    buffer.dst_sel_y = 5;
    buffer.dst_sel_z = 6;
    buffer.dst_sel_w = 7;
    buffer.data_format = data_format;
    buffer.num_format = num_format;
    return buffer;
}
AmdGpu::ColorBuffer Target(u32 width, u32 height, u32 data_format = 10, u32 number_type = 0) {
    AmdGpu::ColorBuffer target{};
    const u32 pitch = (width + 63) & ~63u;
    target.base_address = u32(GuestMemory::Address(GuestMemory::Take<u8>(u64(pitch) * height * 4, 64 * 1024)) >> 8);
    target.pitch.tile_max = pitch / 8 - 1;
    target.slice.tile_max = pitch * ((height + 7) & ~7u) / 64 - 1;
    target.info.format = data_format;
    target.info.number_type = number_type;
    target.attrib.tile_mode_index = AmdGpu::TileMode::DisplayLinearAligned;
    return target;
}

// Everything one draw needs, as the game sets it: four vertex streams of known values, two shaders, one target.
struct Scene {
    static constexpr u32 kInputs = 4, kVertices = 6;
    struct Position { float x, y, z, w; };
    struct Uv { float u, v; };

    explicit Scene(u64 id = 1, std::vector<FetchInput> inputs = std::vector<FetchInput>(kInputs), bool textured = false)
        : inputs_(u32(inputs.size())), textured_(textured) {
        positions = GuestMemory::Take<Position>(kVertices);
        uvs = GuestMemory::Take<Uv>(kVertices);
        colors = GuestMemory::Take<u32>(kVertices);
        normals = GuestMemory::Take<u32>(kVertices);
        for (u32 i = 0; i < kVertices; ++i) {
            positions[i] = {float(i) + 0.5f, float(i) * 2, 0.25f, 1.0f};
            uvs[i] = {float(i) / 8, 1.0f - float(i) / 8};
            colors[i] = 0x01020304u * (i + 1);
            normals[i] = 0x7F000000u | i * 0x101;
        }
        table = GuestMemory::Take<AmdGpu::Buffer>(16);
        const std::array<AmdGpu::Buffer, kInputs> usual{
            Sharp(positions, 14, 7, sizeof(Position), kVertices), Sharp(uvs, 11, 7, sizeof(Uv), kVertices),
            Sharp(colors, 10, 0, 4, kVertices), Sharp(normals, 10, 1, 4, kVertices)};
        for (u32 i = 0; i < inputs_; ++i) {
            table[i] = usual[i % kInputs];
        }
        fetch = WriteFetch(inputs);
        vertex_shader = WriteVertexShader(inputs_, 0x5CE0000 + id);
        pixel_shader = WritePixelShader(textured, 0x9CE0000 + id);
        target = Target(64, 64);
    }

    AmdGpu::Regs Regs() const {
        AmdGpu::Regs& regs = *std::make_unique<AmdGpu::Regs>().release();
        std::unique_ptr<AmdGpu::Regs> own(&regs);
        regs.SetDefaults();
        const auto program = [](AmdGpu::ShaderProgram& to, u64 address, u32 vgprs) {
            to.address = address >> 8;
            to.settings.num_vgprs = vgprs / 4;
            to.settings.num_user_regs = 16;
            to.settings.vgpr_comp_cnt = 3;
        };
        program(regs.vs_program, vertex_shader, 4 + 4 * inputs_);
        const std::array<const void*, 2> pointers{fetch, table};
        std::memcpy(regs.vs_program.user_data.data(), pointers.data(), sizeof(pointers));
        program(regs.ps_program, pixel_shader, 8);
        if (textured_) {
            std::memcpy(regs.ps_program.user_data.data(), &image, sizeof(image));
            std::memcpy(regs.ps_program.user_data.data() + 8, &sampler, sizeof(sampler));
        }
        regs.ps_input_ena.persp_center_ena = regs.ps_input_addr.persp_center_ena = 1;
        regs.vs_output_config.export_count_min_one = std::max(inputs_, 2u) - 2;
        regs.shader_pos_format.pos0 = AmdGpu::ShaderExportComp::FourComp;
        regs.color_export_format.raw = u32(AmdGpu::ShaderExportFormat::ABGR_32);
        regs.color_buffers[0] = target;
        regs.color_target_mask.raw = regs.color_shader_mask.raw = 0xF;
        regs.color_control.mode = AmdGpu::ColorControl::OperationMode::Normal;
        regs.color_control.rop3 = AmdGpu::ColorControl::LogicOp::Copy;
        regs.screen_scissor.bottom_right_x = regs.screen_scissor.bottom_right_y = 4096;
        for (auto* scissor : {&regs.window_scissor, &regs.generic_scissor, &regs.viewport_scissors[0]}) {
            scissor->bottom_right_x = scissor->bottom_right_y = 4096;
            scissor->window_offset_disable = 1;
        }
        regs.viewports[0] = {32, 32, -32, 32, 1, 0};
        regs.viewport_depths[0] = {0, 1};
        for (u32 bit = 0; bit < 6; ++bit) {
            reinterpret_cast<u32&>(regs.viewport_control) |= 1u << bit;
        }
        regs.primitive_type = AmdGpu::PrimitiveType::TriangleList;
        regs.vgt_instance_step_rate_0 = step_rates[0];
        regs.vgt_instance_step_rate_1 = step_rates[1];
        if (adjust) adjust(regs);
        return regs;
    }

    Position* positions;
    Uv* uvs;
    u32* colors;
    u32* normals;
    AmdGpu::Buffer* table;
    u32* fetch;
    u64 vertex_shader, pixel_shader;
    AmdGpu::ColorBuffer target;
    AmdGpu::Image image{};
    AmdGpu::Sampler sampler{};
    std::array<u32, 2> step_rates{1, 1};
    u32 count = 3, instances = 1;
    std::vector<u16> indices; // drawn through an index buffer when not empty
    void (*adjust)(AmdGpu::Regs&) = nullptr; // other registers of one test

private:
    u32 inputs_;
    bool textured_;
};

// A command buffer as the game submits it: registers, then the draw.
class CommandBuffer {
public:
    void Draw(const Scene& scene) {
        static const auto defaults = [] {
            auto regs = std::make_unique<AmdGpu::Regs>();
            regs->SetDefaults();
            return regs;
        }();
        const AmdGpu::Regs regs = scene.Regs();
        Packet(AmdGpu::PM4ItOpcode::ClearState, {0});
        const auto registers = [&](AmdGpu::PM4ItOpcode opcode, u32 base, u32 count) {
            for (u32 i = 0; i < count; ++i) {
                if (regs.reg_array[base + i] != defaults->reg_array[base + i]) {
                    Packet(opcode, {i, regs.reg_array[base + i]});
                }
            }
        };
        registers(AmdGpu::PM4ItOpcode::SetShReg, AmdGpu::Regs::ShRegWordOffset, 0x200);
        registers(AmdGpu::PM4ItOpcode::SetContextReg, AmdGpu::Regs::ContextRegWordOffset, 0x400);
        registers(AmdGpu::PM4ItOpcode::SetUconfigReg, AmdGpu::Regs::UconfigRegWordOffset, 0x400);
        Packet(AmdGpu::PM4ItOpcode::NumInstances, {scene.instances});
        if (scene.indices.empty()) {
            Packet(AmdGpu::PM4ItOpcode::DrawIndexAuto, {scene.count, 2});
            return;
        }
        auto* memory = GuestMemory::Take<u16>(scene.indices.size());
        std::ranges::copy(scene.indices, memory);
        const u32 count = u32(scene.indices.size());
        const u64 address = GuestMemory::Address(memory);
        Packet(AmdGpu::PM4ItOpcode::IndexType, {0});
        Packet(AmdGpu::PM4ItOpcode::DrawIndex2, {count, u32(address), u32(address >> 32), count, 0});
    }
    std::span<const u32> Words() const { return words_; }

private:
    void Packet(AmdGpu::PM4ItOpcode opcode, std::vector<u32> payload) {
        words_.push_back(3u << 30 | u32(payload.size() - 1) << 16 | u32(opcode) << 8);
        words_.insert(words_.end(), payload.begin(), payload.end());
    }
    std::vector<u32> words_;
};

// The renderer keeps these private; an explicit instantiation may name them, so production needs no door for the tests.
namespace reach {
struct Pipelines {
    using Type = Vulkan::PipelineCache Vulkan::Rasterizer::*;
    friend Type Member(Pipelines);
};
struct PreparationMutex {
    using Type = std::mutex Vulkan::DrawPreparation::*;
    friend Type Member(PreparationMutex);
};
struct PreparationQueue {
    using Type = std::deque<std::shared_ptr<Vulkan::DrawPreparation::Submission>> Vulkan::DrawPreparation::*;
    friend Type Member(PreparationQueue);
};
struct PreparationScanner {
    using Type = std::jthread Vulkan::DrawPreparation::*;
    friend Type Member(PreparationScanner);
};
struct PreparationWorkers {
    using Type = std::vector<std::jthread> Vulkan::DrawPreparation::*;
    friend Type Member(PreparationWorkers);
};
template <typename Tag, typename Tag::Type member> struct Named {
    friend typename Tag::Type Member(Tag) { return member; }
};
template struct Named<Pipelines, &Vulkan::Rasterizer::pipeline_cache>;
template struct Named<PreparationMutex, &Vulkan::DrawPreparation::mutex>;
template struct Named<PreparationQueue, &Vulkan::DrawPreparation::submissions>;
template struct Named<PreparationScanner, &Vulkan::DrawPreparation::scanner>;
template struct Named<PreparationWorkers, &Vulkan::DrawPreparation::workers>;
} // namespace reach

// The GPU thread may still be ending the last frame with the renderer, which the game never destroys.
void LetGo(AmdGpu::Liverpool& liverpool) {
    liverpool.SendCommand<true>([&] { liverpool.BindRasterizer(nullptr); });
}

// The Vulkan renderer from its command processor down, over the simulated driver.
class VulkanGame {
public:
    // With a cache folder the session keeps its pipelines there, for the next one.
    explicit VulkanGame(const Gpu& gpu = kRx6600, const char* serial = "CUSA10602", const char* version = "01.00",
                        const std::filesystem::path& cache = {}) {
        driver.Reset(gpu);
        Common::FS::SetUserPath(Common::FS::PathType::CacheDir, cache.empty() ? folder_.path() : cache);
        REQUIRE(cache.empty() || Common::FS::GetUserPath(Common::FS::PathType::CacheDir) == cache);
        Core::Emulator::IdentifyForTest(serial, version);
        AmdGpu::GuestDescriptors::Reset();
        RequireSimulatedDriver();
        instance_ = new Vulkan::Instance(0, false); // its destructor ends Dear ImGui, which never started here
        if (driver.live.empty()) {
            std::printf("FAIL: the renderer did not open the simulated driver\n");
            std::_Exit(3);
        }
        scheduler_ = std::make_unique<Vulkan::Scheduler>(*instance_, true); // recorded on a thread, as the game's draws are
        runtime_ = std::make_unique<Vulkan::Runtime>(*instance_, *scheduler_);
        liverpool = std::make_unique<AmdGpu::Liverpool>();
        rasterizer = std::make_unique<Vulkan::Rasterizer>(*instance_, *scheduler_, *runtime_, liverpool.get());
        rasterizer->MapMemory(guest::kArena, guest::kSize);
        if (!cache.empty() && !Pipelines().StartBackgroundWarmUp(2)) {
            std::printf("FAIL: the pipeline store cannot be read in the background\n");
        }
    }
    ~VulkanGame() {
        Finish();
        Pipelines().Sync();
        LetGo(*liverpool);
        rasterizer.reset();
        liverpool.reset();
        runtime_.reset();
        scheduler_.reset();
    }
    void Submit(const CommandBuffer& commands) { liverpool->SubmitGfx(commands.Words(), {}); }
    void Finish() {
        liverpool->SubmitDone();
        liverpool->WaitGpuIdle();
        liverpool->SendCommand<true>([this] { rasterizer->Finish(); });
    }
    // The draws the driver has executed for this scene.
    std::vector<RecordedDraw> Draw(const Scene& scene) {
        CommandBuffer commands;
        commands.Draw(scene);
        Submit(commands);
        Finish();
        return Drawn();
    }
    static std::vector<RecordedDraw> Drawn() {
        std::scoped_lock lock{driver.mutex};
        return std::exchange(driver.draws, {});
    }

    Vulkan::PipelineCache& Pipelines() { return (*rasterizer).*Member(reach::Pipelines{}); }
    // Early draw preparation with this many workers, which the game itself starts without.
    void Prepare(u32 workers) {
        Finish();
        auto* preparation = rasterizer->DrawPreparationOrNull();
        std::destroy_at(preparation);
        std::construct_at(preparation, Pipelines(), workers);
    }
    // Holds the GPU thread until the result is destroyed, as when it still draws the frame before.
    std::shared_ptr<void> Hold() {
        auto held = std::make_shared<std::binary_semaphore>(0);
        auto gate = std::make_shared<std::binary_semaphore>(0);
        liverpool->SendCommand<false>([held, gate] {
            held->release();
            gate->acquire();
        });
        held->acquire(); // what is submitted before this could still be drawn first
        return std::shared_ptr<void>(nullptr, [gate](void*) { gate->release(); });
    }
    // The workers only run on idle cores, of which a busy computer has none.
    static void RunLikeAnyThread(std::jthread& thread) {
#ifdef _WIN32
        SetThreadPriority(reinterpret_cast<HANDLE>(thread.native_handle()), THREAD_PRIORITY_NORMAL);
#else
        const sched_param usual{};
        pthread_setschedparam(thread.native_handle(), SCHED_OTHER, &usual);
#endif
    }
    // What the workers made of the last submitted draw; still pending when they do not finish within ten seconds.
    u32 WaitPrepared() {
        auto& preparation = *rasterizer->DrawPreparationOrNull();
        RunLikeAnyThread(preparation.*Member(reach::PreparationScanner{}));
        for (auto& worker : preparation.*Member(reach::PreparationWorkers{})) {
            RunLikeAnyThread(worker);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::scoped_lock lock{preparation.*Member(reach::PreparationMutex{})};
                const auto& submissions = preparation.*Member(reach::PreparationQueue{});
                if (!submissions.empty()) {
                    const auto& last = *submissions.back();
                    const u32 state = last.draws[last.num_draws - 1].state.load();
                    if (state != Vulkan::PreparedDraw::Pending) {
                        return state;
                    }
                }
            }
            std::this_thread::yield();
        }
        return Vulkan::PreparedDraw::Pending;
    }

    std::unique_ptr<AmdGpu::Liverpool> liverpool;
    std::unique_ptr<Vulkan::Rasterizer> rasterizer;

private:
    fixture::TempFolder folder_;
    Vulkan::Instance* instance_;
    std::unique_ptr<Vulkan::Scheduler> scheduler_;
    std::unique_ptr<Vulkan::Runtime> runtime_;
};

// What a stream of `T` must have delivered to the shader: the guest's own bytes, vertex by vertex.
template <typename T>
bool Delivers(const RecordedDraw& draw, u32 location, const T* expected, u32 count) {
    for (const auto& stream : draw.streams) {
        if (stream.location != location) {
            continue;
        }
        if (stream.null || stream.elements.size() < count) {
            return false;
        }
        for (u32 i = 0; i < count; ++i) {
            if (stream.elements[i].size() < sizeof(T) || std::memcmp(stream.elements[i].data(), &expected[i], sizeof(T)) != 0) {
                return false;
            }
        }
        return true;
    }
    return false;
}

} // namespace
