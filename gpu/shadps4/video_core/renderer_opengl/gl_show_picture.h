// SPDX-License-Identifier: GPL-2.0-or-later
// Where a finished frame goes in the window's framebuffer, as commands; OpenGL and Direct3D 11 (ANGLE) alike.
#pragma once

#include "tsr_picture.h"
#include "video_core/renderer_opengl/gl_state.h"

namespace OpenGL {

/// The window's framebuffer with nothing left of the game's own state that could cut or tint a full-screen pass.
inline void ResetForPass(GlState& state) {
    using Cap = GlState::Cap;
    state.BindFramebuffer(0);
    for (const Cap cap : {Cap::ScissorTest, Cap::DepthTest, Cap::StencilTest, Cap::CullFace,
                          Cap::PolygonOffsetFill, Cap::DepthClamp, Cap::RasterizerDiscard,
                          Cap::PrimitiveRestart, Cap::ColorLogicOp, Cap::FramebufferSrgb}) {
        state.Enable(cap, false);
    }
    state.ClipDistances(0);
    for (u32 cb = 0; cb < GlState::MaxColorTargets; ++cb) {
        state.BlendEnable(cb, false);
        state.ColorMask(cb, 0xF);
    }
    state.PolygonMode(GL_FILL);
    state.DepthRange(0.0, 1.0);
    state.DepthMask(GL_TRUE);
}

struct ShownPicture {
    GLuint texture = 0; ///< 0: nothing yet, the window stays black
    int width = 0, height = 0;
    GLuint vertex_array = 0, program = 0, sampler = 0;
};

/// The whole window black, then the whole frame in its place; leaves the viewport on the window for the overlay.
inline void DrawPicture(GlState& state, const ShownPicture& picture, int window_width, int window_height, bool stretch) {
    state.Viewport(0, 0, window_width, window_height);
    gl::ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl::Clear(GL_COLOR_BUFFER_BIT);
    if (picture.texture != 0 && picture.width > 0 && picture.height > 0) {
        const TsrPicture::Area shown = stretch ? TsrPicture::Area{0, 0, window_width, window_height}
                                               : TsrPicture::Fit(picture.width, picture.height, window_width, window_height);
        // GL counts from the bottom; an odd margin must still match the overlay's bars, which count from the top.
        state.Viewport(shown.x, window_height - shown.y - shown.height, shown.width, shown.height);
        state.BindVertexArray(picture.vertex_array);
        state.UseProgram(picture.program);
        state.BindTexture(0, GL_TEXTURE_2D, picture.texture);
        state.BindSampler(0, picture.sampler);
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
    }
    state.Viewport(0, 0, window_width, window_height);
}

} // namespace OpenGL
