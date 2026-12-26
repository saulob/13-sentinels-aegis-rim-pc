// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdio>
#include "common/types.h"
#include "video_core/host_shaders/gl_fsr_easu_frag.h"
#include "video_core/host_shaders/gl_fsr_rcas_frag.h"
#include "video_core/host_shaders/gl_smaa_0_frag.h"
#include "video_core/host_shaders/gl_smaa_0_vert.h"
#include "video_core/host_shaders/gl_smaa_1_frag.h"
#include "video_core/host_shaders/gl_smaa_1_vert.h"
#include "video_core/host_shaders/gl_smaa_2_frag.h"
#include "video_core/host_shaders/gl_smaa_2_vert.h"
#include "video_core/renderer_opengl/gl_post_process.h"
#include "video_core/renderer_opengl/gl_state.h"

#define A_CPU
#include "video_core/host_shaders/fsr/ffx_a.h"
#include "video_core/host_shaders/fsr/ffx_fsr1.h"

#include "video_core/host_shaders/smaa/AreaTex.h"
#include "video_core/host_shaders/smaa/SearchTex.h"

namespace OpenGL {
namespace {

constexpr const char* DesktopVersion = "#version 330 core\n";
constexpr const char* GlesVersion = "#version 300 es\nprecision highp float;\nprecision highp int;\n";

constexpr const char* TriangleVertex = R"(
void main() {
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

} // namespace

GLuint BuildProgram(bool gles, const char* vertex_source, const char* fragment_source, std::string& error) {
    std::array<GLchar, 1024> log{};
    const GLuint program = gl::CreateProgram();
    bool compiled = true;
    for (const auto& [type, body] : {std::pair{GLenum(GL_VERTEX_SHADER), vertex_source},
                                     std::pair{GLenum(GL_FRAGMENT_SHADER), fragment_source}}) {
        const GLuint shader = gl::CreateShader(type);
        const std::string text = std::string{gles ? GlesVersion : DesktopVersion} + body;
        const char* source = text.c_str();
        gl::ShaderSource(shader, 1, &source, nullptr);
        gl::CompileShader(shader);
        GLint status = GL_FALSE;
        gl::GetShaderiv(shader, GL_COMPILE_STATUS, &status);
        if (!status && compiled) {
            compiled = false;
            gl::GetShaderInfoLog(shader, GLsizei(log.size()), nullptr, log.data());
            error = std::string{"a presentation shader did not compile: "} + log.data();
        }
        gl::AttachShader(program, shader);
        gl::DeleteShader(shader);
    }
    if (compiled) {
        gl::LinkProgram(program);
        GLint linked = GL_FALSE;
        gl::GetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) {
            return program;
        }
        gl::GetProgramInfoLog(program, GLsizei(log.size()), nullptr, log.data());
        error = std::string{"a presentation shader did not link: "} + log.data();
    }
    gl::DeleteProgram(program);
    return 0;
}

PostProcess::PostProcess(GlState& state_, bool gles_, GLuint vertex_array_, GLuint linear_sampler_)
    : state{state_}, gles{gles_}, vertex_array{vertex_array_}, linear_sampler{linear_sampler_} {}

bool PostProcess::CreatePrograms() {
    std::string error;
    const auto build = [&](Pass& pass, const char* vertex, const char* fragment, const char* parameters) {
        pass.program = BuildProgram(gles, vertex, fragment, error);
        if (!pass.program) {
            return false;
        }
        state.UseProgram(pass.program);
        pass.parameters = gl::GetUniformLocation(pass.program, parameters);
        for (GLint unit = 0; unit < 3; ++unit) {
            gl::Uniform1i(gl::GetUniformLocation(pass.program, ("tex" + std::to_string(unit)).c_str()), unit);
        }
        return true;
    };
    if (build(smaa[0], GL_SMAA_0_VERT, GL_SMAA_0_FRAG, "rt_metrics") &&
        build(smaa[1], GL_SMAA_1_VERT, GL_SMAA_1_FRAG, "rt_metrics") &&
        build(smaa[2], GL_SMAA_2_VERT, GL_SMAA_2_FRAG, "rt_metrics") &&
        build(easu, TriangleVertex, GL_FSR_EASU_FRAG, "constants") &&
        build(rcas, TriangleVertex, GL_FSR_RCAS_FRAG, "constants")) {
        return true;
    }
    std::printf("OpenGL: anti-aliasing, upscaling and sharpening are unavailable: %s\n", error.c_str());
    return false;
}

void PostProcess::CreateLookups() {
    gl::GenSamplers(1, &point_sampler);
    for (const auto& [name, value] : {std::pair{GL_TEXTURE_MIN_FILTER, GL_NEAREST}, {GL_TEXTURE_MAG_FILTER, GL_NEAREST},
                                      {GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE}, {GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE}}) {
        gl::SamplerParameteri(point_sampler, GLenum(name), value);
    }
    const auto upload = [&](GLuint& texture, GLenum internal, GLenum format, int width, int height, const void* data) {
        gl::GenTextures(1, &texture);
        state.BindForEdit(GL_TEXTURE_2D, texture);
        gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl::TexImage2D(GL_TEXTURE_2D, 0, GLint(internal), width, height, 0, format, GL_UNSIGNED_BYTE, data);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    };
    upload(area_texture, GL_RG8, GL_RG, AREATEX_WIDTH, AREATEX_HEIGHT, areaTexBytes);
    upload(search_texture, GL_R8, GL_RED, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, searchTexBytes);
}

bool PostProcess::Resize(Target& target, GLenum format, int width, int height) {
    if (!target.framebuffer) {
        gl::GenFramebuffers(1, &target.framebuffer);
        gl::GenTextures(1, &target.texture);
    }
    if (target.width == width && target.height == height) {
        return true;
    }
    const GLenum layout = format == GL_RG8 ? GL_RG : GL_RGBA;
    const GLenum type = format == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
    state.BindForEdit(GL_TEXTURE_2D, target.texture);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GLint(format), width, height, 0, layout, type, nullptr);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    state.BindFramebuffer(target.framebuffer);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
    const GLenum attachment = GL_COLOR_ATTACHMENT0;
    gl::DrawBuffers(1, &attachment);
    if (gl::CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::printf("OpenGL: anti-aliasing, upscaling and sharpening are unavailable: no %dx%d target\n", width,
                    height);
        return false;
    }
    target.width = width;
    target.height = height;
    return true;
}

bool PostProcess::Begin(const PostPlan& plan, int image_width, int image_height) {
    if (!created) {
        created = true;
        usable = CreatePrograms();
        if (usable) {
            CreateLookups();
        }
    }
    if (!usable) {
        return false;
    }
    usable = Resize(image, GL_RGBA16F, image_width, image_height);
    if (usable && plan.smaa) {
        usable = Resize(edges, GL_RG8, image_width, image_height) &&
                 Resize(weights, GL_RGBA8, image_width, image_height) &&
                 Resize(blended, GL_RGBA16F, image_width, image_height);
    }
    if (usable && plan.fsr) {
        usable = Resize(upscaled, GL_RGBA16F, plan.width, plan.height) &&
                 (!plan.rcas || Resize(sharpened, GL_RGBA16F, plan.width, plan.height));
    }
    if (usable) {
        state.BindFramebuffer(image.framebuffer);
    }
    return usable;
}

void PostProcess::Draw(const Pass& pass, const Target& target, std::initializer_list<GLuint> inputs) {
    state.BindFramebuffer(target.framebuffer);
    state.Viewport(0, 0, target.width, target.height);
    state.BindVertexArray(vertex_array);
    state.UseProgram(pass.program);
    GLuint unit = 0;
    for (const GLuint texture : inputs) {
        state.BindTexture(unit, GL_TEXTURE_2D, texture);
        state.BindSampler(unit, texture == search_texture ? point_sampler : linear_sampler);
        ++unit;
    }
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
}

GLuint PostProcess::RunSmaa() {
    const float width = float(image.width), height = float(image.height);
    for (const Pass& pass : smaa) {
        state.UseProgram(pass.program);
        gl::Uniform4f(pass.parameters, 1.0f / width, 1.0f / height, width, height);
    }
    // Edge detection discards the pixels without edges.
    state.BindFramebuffer(edges.framebuffer);
    gl::ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    gl::Clear(GL_COLOR_BUFFER_BIT);
    Draw(smaa[0], edges, {image.texture});
    Draw(smaa[1], weights, {edges.texture, area_texture, search_texture});
    Draw(smaa[2], blended, {image.texture, weights.texture});
    return blended.texture;
}

GLuint PostProcess::RunFsr(GLuint source, const PostPlan& plan, float rcas_attenuation) {
    std::array<std::array<AU1, 4>, 4> constants{};
    FsrEasuCon(constants[0].data(), constants[1].data(), constants[2].data(), constants[3].data(), AF1(image.width),
               AF1(image.height), AF1(image.width), AF1(image.height), AF1(plan.width), AF1(plan.height));
    state.UseProgram(easu.program);
    gl::Uniform4uiv(easu.parameters, 4, constants[0].data());
    Draw(easu, upscaled, {source});
    if (!plan.rcas) {
        return upscaled.texture;
    }
    FsrRcasCon(constants[0].data(), rcas_attenuation);
    state.UseProgram(rcas.program);
    gl::Uniform4uiv(rcas.parameters, 1, constants[0].data());
    Draw(rcas, sharpened, {upscaled.texture});
    return sharpened.texture;
}

GLuint PostProcess::Run(const PostPlan& plan, float rcas_attenuation) {
    const GLuint smooth = plan.smaa ? RunSmaa() : image.texture;
    return plan.fsr ? RunFsr(smooth, plan, rcas_attenuation) : smooth;
}

} // namespace OpenGL
