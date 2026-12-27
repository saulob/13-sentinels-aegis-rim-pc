// Report 13S-V7K86M: the OpenGL renderer over a table of recording functions, as desktop OpenGL and as the OpenGL ES that
// ANGLE turns into Direct3D 11. The renderer is the game's; no OpenGL, ANGLE or Direct3D runs.
#pragma once

#include "bugreports02_draws.h"

#include "video_core/renderer_opengl/gl_api.h"
#include "video_core/renderer_opengl/gl_rasterizer.h"

namespace {

struct GlAttribute {
    bool enabled = false, integer = false, normalized = false;
    GLint size = 0;
    GLenum type = 0;
    GLsizei stride = 0;
    u64 pointer = 0;
    GLuint buffer = 0, divisor = 0;
    std::vector<std::vector<u8>> elements{}; // the bytes read for each vertex or instance step
};
struct GlDraw {
    GLenum mode = 0;
    GLsizei count = 0, instances = 0;
    u64 program = 0; // the hash of its sources
    std::string vertex_source{};
    std::map<GLuint, GlAttribute> attributes{};
    std::map<GLuint, GLuint> textures{}, samplers{}; // by unit
    GLuint framebuffer = 0;
    std::map<GLenum, GLuint> targets{};
};

struct GlDriver {
    GLuint next = 1;
    std::map<GLuint, std::vector<u8>> buffers;
    std::map<GLuint, u64> shaders, programs;
    std::map<GLuint, GLenum> shader_types;
    std::map<GLuint, std::string> sources, vertex_sources; // of shaders, of programs
    std::map<GLuint, GlAttribute> attributes;
    std::map<GLuint, std::map<GLenum, GLint>> sampler_ints;
    std::map<GLuint, std::map<GLenum, float>> sampler_floats;
    std::map<GLuint, std::array<float, 4>> sampler_borders;
    std::map<GLuint, std::map<GLenum, GLuint>> framebuffers;
    std::map<GLuint, GLenum> texture_formats;
    std::map<GLuint, GLuint> bound_textures, bound_samplers;
    GLuint array_buffer = 0, element_buffer = 0, program = 0, framebuffer = 0, unit = 0;
    std::vector<GlDraw> draws;
    std::vector<std::string> misuse;
};
GlDriver gl_driver;

u32 GlBytes(GLenum type, GLint size) {
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return u32(size);
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return u32(size) * 2;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return u32(size) * 4;
    default: return 4; // the packed formats
    }
}
const u8* GlData(GLuint buffer, u64 pointer, u64 size) {
    if (!buffer) {
        return reinterpret_cast<const u8*>(pointer); // client memory
    }
    const auto found = gl_driver.buffers.find(buffer);
    return found != gl_driver.buffers.end() && pointer + size <= found->second.size() ? found->second.data() + pointer : nullptr;
}
void GlRecord(GLenum mode, GLsizei count, GLsizei instances, u32 first, const std::vector<u32>& indices) {
    GlDraw draw{.mode = mode, .count = count, .instances = instances, .program = gl_driver.programs[gl_driver.program],
                .vertex_source = gl_driver.vertex_sources[gl_driver.program]};
    draw.textures = gl_driver.bound_textures;
    draw.samplers = gl_driver.bound_samplers;
    draw.framebuffer = gl_driver.framebuffer;
    draw.targets = gl_driver.framebuffers[gl_driver.framebuffer];
    for (auto [location, attribute] : gl_driver.attributes) {
        if (!attribute.enabled) {
            continue;
        }
        const u32 size = GlBytes(attribute.type, attribute.size);
        const u32 steps = std::min<u32>(attribute.divisor ? (instances + attribute.divisor - 1) / attribute.divisor : count, 64);
        for (u32 i = 0; i < steps; ++i) {
            const u64 step = attribute.divisor ? i : first + (indices.empty() ? i : indices[i]);
            const u8* data = GlData(attribute.buffer, attribute.pointer + step * attribute.stride, size);
            if (!data) {
                gl_driver.misuse.push_back("a draw reads outside its vertex buffer");
                break;
            }
            attribute.elements.emplace_back(data, data + size);
        }
        draw.attributes.emplace(location, std::move(attribute));
    }
    gl_driver.draws.push_back(std::move(draw));
}
void GlElements(GLenum mode, GLsizei count, GLenum type, const void* offset, GLsizei instances, GLint base) {
    std::vector<u32> indices;
    const u32 size = type == GL_UNSIGNED_SHORT ? 2 : 4;
    if (const u8* data = GlData(gl_driver.element_buffer, reinterpret_cast<u64>(offset), u64(count) * size)) {
        for (GLsizei i = 0; i < count; ++i) {
            u32 index = 0;
            std::memcpy(&index, data + i * size, size);
            indices.push_back(index + u32(base));
        }
    } else {
        gl_driver.misuse.push_back("a draw reads outside its index buffer");
    }
    GlRecord(mode, count, instances, 0, indices);
}
void GlAttributePointer(GLuint location, GLint size, GLenum type, bool normalized, bool integer, GLsizei stride, const void* pointer) {
    if (size < 1 || size > 4 || !type || stride < 0) {
        gl_driver.misuse.push_back("an invalid vertex attribute");
    }
    auto& attribute = gl_driver.attributes[location];
    attribute.size = size;
    attribute.type = type;
    attribute.normalized = normalized;
    attribute.integer = integer;
    attribute.stride = stride;
    attribute.pointer = reinterpret_cast<u64>(pointer);
    attribute.buffer = gl_driver.array_buffer;
}
void GlNames(GLsizei count, GLuint* out) {
    for (GLsizei i = 0; i < count; ++i) {
        out[i] = gl_driver.next++;
    }
}
template <typename R, typename... A> void GlNothing(R (*&function)(A...)) {
    function = [](A...) -> R { return R(); };
}

void InstallGl() {
    gl_driver = {};
#define TSR_TEST_CORE(prototype, name) GlNothing(gl::name);
#define TSR_TEST_EXTENSION(type, name) GlNothing(gl::name);
    TSR_GL_CORE_FUNCTIONS(TSR_TEST_CORE)
    TSR_GL_EXTENSION_FUNCTIONS(TSR_TEST_EXTENSION)
    TSR_GL_OPTIONAL_FUNCTIONS(TSR_TEST_EXTENSION)
#undef TSR_TEST_CORE
#undef TSR_TEST_EXTENSION
    gl::GenBuffers = [](GLsizei n, GLuint* out) { GlNames(n, out); };
    gl::GenTextures = [](GLsizei n, GLuint* out) { GlNames(n, out); };
    gl::GenSamplers = [](GLsizei n, GLuint* out) { GlNames(n, out); };
    gl::GenFramebuffers = [](GLsizei n, GLuint* out) { GlNames(n, out); };
    gl::GenVertexArrays = [](GLsizei n, GLuint* out) { GlNames(n, out); };
    gl::CreateShader = [](GLenum type) -> GLuint {
        gl_driver.shader_types[gl_driver.next] = type;
        return gl_driver.next++;
    };
    gl::CreateProgram = []() -> GLuint { return gl_driver.next++; };
    gl::ShaderSource = [](GLuint shader, GLsizei count, const GLchar* const* text, const GLint* lengths) {
        u64 hash = 0;
        for (GLsizei i = 0; i < count; ++i) {
            const std::string_view part(text[i], lengths ? size_t(lengths[i]) : std::strlen(text[i]));
            hash = hash * 31 + XXH3_64bits(part.data(), part.size());
            gl_driver.sources[shader] += part;
        }
        gl_driver.shaders[shader] = hash;
    };
    gl::AttachShader = [](GLuint program, GLuint shader) {
        gl_driver.programs[program] = gl_driver.programs[program] * 31 + gl_driver.shaders[shader];
        if (gl_driver.shader_types[shader] == GL_VERTEX_SHADER) {
            gl_driver.vertex_sources[program] = gl_driver.sources[shader];
        }
    };
    gl::GetShaderiv = [](GLuint, GLenum, GLint* out) { *out = GL_TRUE; };
    gl::GetProgramiv = [](GLuint, GLenum, GLint* out) { *out = GL_TRUE; };
    gl::GetUniformLocation = [](GLuint, const GLchar*) -> GLint { return GLint(gl_driver.next++); };
    gl::UseProgram = [](GLuint program) { gl_driver.program = program; };
    gl::GetIntegerv = [](GLenum what, GLint* out) {
        *out = what == GL_MAX_TEXTURE_BUFFER_SIZE ? 128 * 1024 * 1024 : 16384;
        if (what == GL_MAX_VIEWPORT_DIMS) {
            out[1] = 16384;
        }
    };
    gl::GetFloatv = [](GLenum, GLfloat* out) { *out = 16; };
    gl::CheckFramebufferStatus = [](GLenum) -> GLenum { return GL_FRAMEBUFFER_COMPLETE; };
    gl::ClientWaitSync = [](GLsync, GLbitfield, GLuint64) -> GLenum { return GL_ALREADY_SIGNALED; };
    gl::BindBuffer = [](GLenum target, GLuint buffer) { (target == GL_ARRAY_BUFFER ? gl_driver.array_buffer : gl_driver.element_buffer) = buffer; };
    gl::BufferData = [](GLenum, GLsizeiptr size, const void*, GLenum) { gl_driver.buffers[gl_driver.array_buffer].assign(size_t(size), 0); };
    gl::MapBufferRange = [](GLenum, GLintptr offset, GLsizeiptr, GLbitfield) -> void* { return gl_driver.buffers[gl_driver.array_buffer].data() + offset; };
    gl::BufferStorage = [](GLenum, GLsizeiptr size, const void*, GLbitfield) { gl_driver.buffers[gl_driver.array_buffer].assign(size_t(size), 0); };
    gl::EnableVertexAttribArray = [](GLuint location) { gl_driver.attributes[location].enabled = true; };
    gl::DisableVertexAttribArray = [](GLuint location) { gl_driver.attributes[location].enabled = false; };
    gl::VertexAttribPointer = [](GLuint location, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) {
        GlAttributePointer(location, size, type, normalized, false, stride, pointer);
    };
    gl::VertexAttribIPointer = [](GLuint location, GLint size, GLenum type, GLsizei stride, const void* pointer) {
        GlAttributePointer(location, size, type, false, true, stride, pointer);
    };
    gl::VertexAttribDivisor = [](GLuint location, GLuint divisor) { gl_driver.attributes[location].divisor = divisor; };
    gl::ActiveTexture = [](GLenum unit) { gl_driver.unit = unit - GL_TEXTURE0; };
    gl::BindTexture = [](GLenum, GLuint texture) { gl_driver.bound_textures[gl_driver.unit] = texture; };
    gl::BindSampler = [](GLuint unit, GLuint sampler) { gl_driver.bound_samplers[unit] = sampler; };
    gl::TexImage2D = [](GLenum, GLint, GLint format, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) {
        gl_driver.texture_formats[gl_driver.bound_textures[gl_driver.unit]] = GLenum(format);
    };
    gl::SamplerParameteri = [](GLuint sampler, GLenum what, GLint value) { gl_driver.sampler_ints[sampler][what] = value; };
    gl::SamplerParameterf = [](GLuint sampler, GLenum what, GLfloat value) { gl_driver.sampler_floats[sampler][what] = value; };
    gl::SamplerParameterfv = [](GLuint sampler, GLenum, const GLfloat* value) { std::copy_n(value, 4, gl_driver.sampler_borders[sampler].begin()); };
    gl::BindFramebuffer = [](GLenum target, GLuint framebuffer) {
        if (target != GL_READ_FRAMEBUFFER) {
            gl_driver.framebuffer = framebuffer;
        }
    };
    gl::FramebufferTexture2D = [](GLenum target, GLenum attachment, GLenum, GLuint texture, GLint) {
        if (target != GL_READ_FRAMEBUFFER) {
            gl_driver.framebuffers[gl_driver.framebuffer][attachment] = texture;
        }
    };
    gl::DrawArrays = [](GLenum mode, GLint first, GLsizei count) { GlRecord(mode, count, 1, u32(first), {}); };
    gl::DrawArraysInstanced = [](GLenum mode, GLint first, GLsizei count, GLsizei instances) { GlRecord(mode, count, instances, u32(first), {}); };
    gl::DrawElementsInstancedBaseVertex = [](GLenum mode, GLsizei count, GLenum type, const void* offset, GLsizei instances, GLint base) {
        GlElements(mode, count, type, offset, instances, base);
    };
    gl::DrawElementsInstanced = [](GLenum mode, GLsizei count, GLenum type, const void* offset, GLsizei instances) {
        GlElements(mode, count, type, offset, instances, 0);
    };
}

// The OpenGL renderer from its command processor down.
class GlGame {
public:
    explicit GlGame(bool gles, const char* serial = "CUSA10602", const char* version = "01.00") {
        InstallGl();
        AmdGpu::GuestDescriptors::Reset();
        Common::FS::SetUserPath(Common::FS::PathType::CacheDir, folder_.path());
        Core::Emulator::IdentifyForTest(serial, version);
        const OpenGL::Capabilities capabilities{.major = gles ? 3 : 4, .minor = 3, .s3tc = true, .bptc = true, .anisotropy = true,
                                                .draw_buffers_blend = true, .buffer_storage = false,
                                                .max_texture_buffer_texels = 128 * 1024 * 1024, .gles = gles, .s3tc_srgb = true,
                                                .rgtc = true, .norm16 = true, .depth_clamp = true, .max_texture_size = 16384};
        liverpool = std::make_unique<AmdGpu::Liverpool>();
        rasterizer = std::make_unique<OpenGL::Rasterizer>(liverpool.get(), capabilities);
    }
    ~GlGame() {
        Finish();
        LetGo(*liverpool);
        rasterizer.reset();
        liverpool.reset();
    }
    void Submit(const CommandBuffer& commands) { liverpool->SubmitGfx(commands.Words(), {}); }
    void Finish() {
        liverpool->SubmitDone();
        liverpool->WaitGpuIdle();
        liverpool->SendCommand<true>([] {});
    }
    std::vector<GlDraw> Draw(const Scene& scene) {
        CommandBuffer commands;
        commands.Draw(scene);
        Submit(commands);
        Finish();
        return std::exchange(gl_driver.draws, {});
    }

    std::unique_ptr<AmdGpu::Liverpool> liverpool;
    std::unique_ptr<OpenGL::Rasterizer> rasterizer;

private:
    fixture::TempFolder folder_;
};

template <typename T>
bool Delivers(const GlDraw& draw, GLuint location, const T* expected, u32 count) {
    const auto found = draw.attributes.find(location);
    if (found == draw.attributes.end() || found->second.elements.size() < count) {
        return false;
    }
    for (u32 i = 0; i < count; ++i) {
        const auto& element = found->second.elements[i];
        if (element.size() < sizeof(T) || std::memcmp(element.data(), &expected[i], sizeof(T)) != 0) {
            return false;
        }
    }
    return true;
}

} // namespace
