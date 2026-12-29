// Which SDL renderers the launcher's window tries, and the recovery after one took the launcher with it. The game's
// Renderer setting has no part in it.
#pragma once

#include <string_view>
#include <vector>

namespace tsr {

// Its marker is there while an accelerated renderer is brought up; a later start that finds it left recovers once.
inline constexpr char kRendererMarkerName[] = "launcher_renderer";

struct RendererAttempt {
    const char* name;
    const char* framebuffer_hint; // the software renderer's SDL_HINT_FRAMEBUFFER_ACCELERATION; null for an accelerated one
};

// Never SDL's "vulkan" or "gpu" drivers: the launcher opens without Vulkan. Windows stays in software, as a Direct3D
// device races the NVIDIA driver's threads at teardown.
inline std::vector<RendererAttempt> LauncherRendererAttempts(bool windows, bool recovering,
                                                             std::string_view video_driver) {
    // SDL draws the software renderer's surface through a render driver unless told not to. Wayland has no surface of
    // its own, so only OpenGL may carry it there.
    const RendererAttempt software{"software", video_driver == "wayland" ? "opengl" : "0"};
    if (windows || recovering) {
        return {software};
    }
    return {{"opengl", nullptr}, {"opengles2", nullptr}, software};
}

// The first renderer that is created and, when accelerated, draws a frame; nullptr when none does.
template <typename Create, typename Draws, typename Destroy>
auto FirstRenderer(const std::vector<RendererAttempt>& attempts, Create create, Draws draws, Destroy destroy) {
    using Renderer = decltype(create(attempts.front()));
    for (const RendererAttempt& attempt : attempts) {
        Renderer renderer = create(attempt);
        if (renderer && (attempt.framebuffer_hint || draws(renderer))) {
            return renderer;
        }
        if (renderer) {
            destroy(renderer);
        }
    }
    return Renderer{};
}

} // namespace tsr
