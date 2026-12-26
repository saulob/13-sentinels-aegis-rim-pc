// SPDX-License-Identifier: GPL-2.0-or-later
// SMAA, FSR 1 and RCAS between the game's image and the presented frame.
#pragma once

#include <array>
#include <string>
#include "video_core/renderer_opengl/gl_api.h"
#include "video_core/renderer_opengl/gl_post_plan.h"

namespace OpenGL {

class GlState;

/// 0 and the driver's message when the shaders do not compile.
GLuint BuildProgram(bool gles, const char* vertex_source, const char* fragment_source, std::string& error);

class PostProcess {
public:
    PostProcess(GlState& state, bool gles, GLuint vertex_array, GLuint linear_sampler);

    /// Prepares the targets and binds the one that takes the image with linear colour. False when this context
    /// cannot run the passes.
    bool Begin(const PostPlan& plan, int image_width, int image_height);

    /// Runs the planned passes on that image and returns the texture with the linear result.
    GLuint Run(const PostPlan& plan, float rcas_attenuation);

private:
    struct Target {
        GLuint framebuffer{}, texture{};
        int width{}, height{};
    };
    struct Pass {
        GLuint program{};
        GLint parameters = -1;
    };

    bool CreatePrograms();
    void CreateLookups();
    bool Resize(Target& target, GLenum format, int width, int height);
    void Draw(const Pass& pass, const Target& target, std::initializer_list<GLuint> inputs);
    GLuint RunSmaa();
    GLuint RunFsr(GLuint source, const PostPlan& plan, float rcas_attenuation);

    GlState& state;
    bool gles;
    bool created{}, usable{};
    GLuint vertex_array, linear_sampler, point_sampler{};
    GLuint area_texture{}, search_texture{};
    std::array<Pass, 3> smaa{};
    Pass easu{}, rcas{};
    Target image, edges, weights, blended, upscaled, sharpened;
};

} // namespace OpenGL
