// SPDX-License-Identifier: GPL-2.0-or-later
// The port's overlay (Dear ImGui): the Options menu, the cheat panel, the game's save list and text dialogs, loading notes,
// the frame counter and notices, drawn by the presenter into the swapchain image after the game frame.

#pragma once

#include <string>
#include <vector>
#include "common/types.h"
#include "tsr_dialog_input.h"
#include "tsr_png.h"
#include "video_core/renderer_vulkan/vk_common.h"

union SDL_Event;

namespace Vulkan {
class Instance;
}

namespace TsrOverlay {

/// Present thread, once: the ImGui context and its Vulkan backend.
void Init(const Vulkan::Instance& instance, vk::Format format, u32 image_count);
/// The same with OpenGL: on the thread that owns the context.
void InitOpenGL();

/// Window thread, for every SDL event: true when the overlay consumed it.
bool HandleEvent(const SDL_Event& event);

/// Start-up loading screen (pipeline cache warm-up): `total` 0 shows no count.
void SetLoading(bool active, u32 done, u32 total);
/// Background cache warm-up: a small corner note while the game runs; `total` 0 hides it.
void SetBackgroundLoading(u32 done, u32 total);

/// A short message at the top of the screen for two seconds (any thread).
void ShowNotice(const std::string& text);

/// Black covers what a wider or taller picture shows outside its middle part of this shape; 0 covers nothing (any thread).
void SetOutsideCovered(float kept);

/// Whether anything is drawn this frame.
bool Visible();

/// Counts a presented game frame (the frame rate in the window title).
void LogPresent();
u64 PresentedFrames();
/// Where it counts them, for atomic reads.
const u64* PresentedFrameCounter();

/// Present thread: draws into `view` (layout ColorAttachmentOptimal).
void Render(vk::CommandBuffer cmdbuf, vk::ImageView view, vk::Extent2D extent);
/// The same over the bound OpenGL framebuffer.
void RenderOpenGL(u32 width, u32 height);

/// The window's display content scale (DPI).
void SetDisplayScale(float scale);

/// A menu or a game dialog is shown: the game's input is held neutral.
bool CapturesInput();
/// How many times one has taken it.
u32 Captures();

/// The runtime's buttons (PS4 bits) that move and confirm the save list, polled every frame.
void SetChoiceInput(uint32_t (*buttons)());
/// The PS4 bits an SDL gamepad button and a key (scancode) press.
void SetBindings(TsrDialog::Bindings pad_button, TsrDialog::Bindings key);
u32 PadBits(int sdl_button);
/// Reads the save list's buttons now (also done every presented frame).
void PollChoiceInput();

/// Window thread: the game's text dialog (sceImeDialog). Shown as a box on screen until
/// `active` is false; typing goes to the window (sdl_window), the box only displays it.
void SetTextEntry(bool active, const std::string& prompt, const std::string& text);

/// The game's save list: shown until the player chooses or cancels (tsr_dialog_input.h).
/// `pictures`: one per item (empty = none), drawn beside its text.
/// PollChoice: -1 while open, -2 cancelled, else the chosen index.
void BeginChoice(const std::string& title, const std::vector<std::string>& items,
                 std::vector<TsrPng::Image> pictures, int focus);
int PollChoice();

} // namespace TsrOverlay
