// SPDX-License-Identifier: GPL-2.0-or-later
// The video core's view of tsr.ini: read once at start, changed live by F11, the HUD keys and the Options menu.
// Readers load the atomics every frame.

#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL_scancode.h>

namespace TsrSettings {

enum Feature : unsigned {
    RenderResolution = 1u << 0,
    AllFeatures = RenderResolution,
};

struct Values {
    // Frame counter overlay: font size in percent and corner (0 top left, 1 top right, 2 bottom left, 3 bottom right).
    std::atomic<bool> show_fps{false};
    std::atomic<int> overlay_scale{100}, overlay_corner{1};
    std::atomic<int> display_mode{0};
    std::atomic<bool> vsync{true};
    std::atomic<int> presentation{0}; ///< TsrGraphics::Presentation: letterbox or stretch
    std::atomic<bool> fsr1{false};
    std::atomic<bool> rcas{true};
    std::atomic<int> rcas_strength{75};
    std::atomic<bool> smaa{false};
    std::string graphics_card; ///< exact Vulkan device name; empty: the first usable device. Set by Load() only
    std::atomic<int> renderer{0}; ///< TsrRenderer::Choice; read once at start
    std::atomic<int> anisotropy{0}; ///< 0: the game's own; 2, 4, 8 or 16 times
    // Set by the presenter: sharpening ran on the last frame, the game's image and the window it is shown in.
    std::atomic<bool> rcas_applied{false};
    std::atomic<int> image_width{0}, image_height{0}, window_width{0}, window_height{0};
    // The game window: size in pixels (0: the loader's size), 1-based monitor (tsr_displays.h), frame rate and render
    // resolution in the title.
    std::atomic<int> requested_width{0}, requested_height{0};
    std::atomic<int> monitor{1};
    std::atomic<bool> show_fps_title{false}, show_resolution_title{false};
    // Read once at start: render_resolution as tsr.ini names it (Load() only).
    std::string render_resolution{"native"};
    // The same for display_aspect, true_ultrawide and true_aspect_ratio.
    std::string display_aspect{"16:9"};
    std::atomic<bool> true_ultrawide{false}, true_aspect_ratio{false};
    // What the running game build supports (Feature bits), set by the loader.
    std::atomic<unsigned> features{AllFeatures};
    // The game confirms with Circle and cancels with Cross (Japanese Menu Buttons), set by the loader.
    std::atomic<bool> circle_confirms{false};
    // Set by the window: the refresh rate of the display it opened on; 0 when unknown.
    std::atomic<double> display_refresh_hz{0.0};
    // Set by the window before it is ready: the display it was opened on, and its size in Windowed mode (else 0).
    std::atomic<int> display_width{0}, display_height{0}, opened_width{0}, opened_height{0};
    // Presentation pacing (driver.cpp). 0: Unlimited.
    std::atomic<int> frame_rate{60};
    // Port hotkeys as SDL scancodes (tsr_keys.h). 0: the Cheats menu's is also another control's key, which keeps it.
    std::atomic<int> window_mode_key{SDL_SCANCODE_F11};
    std::atomic<int> cheats_key{SDL_SCANCODE_F10};
};

/// Switches the frame counter for the session.
inline constexpr int kFrameCounterKey = SDL_SCANCODE_F2;

Values& Get();

/// Reads the file into `values`; a missing file, key or invalid value keeps what `values` holds. False when the
/// file cannot be read.
bool Read(const std::string& path, Values& values);
/// Read() into Get() and the file SaveDisplayMode() updates. Once, before the window and the renderer start.
void Load(const std::string& path);
/// Writes the display mode alone (F11); every other line of the file is kept.
bool SaveDisplayMode();

using Entries = std::vector<std::pair<std::string, std::string>>;
/// Writes the given keys as the Options menu changes them; every other line of the file is kept.
bool SaveEntries(const Entries& entries);

/// One "key = value" line as the launcher's settings file reads it; false for comments and other lines.
bool ParseLine(const std::string& line, std::string& key, std::string& value);
/// "1", "on", "yes" and "true" are true, "0", "off", "no" and "false" are false; anything else is `fallback`.
bool ParseBool(const std::string& value, bool fallback);

} // namespace TsrSettings
