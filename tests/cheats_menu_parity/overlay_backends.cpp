// Stands in for the renderer backends tsr_overlay.cpp calls. Nothing is drawn to a window or a GPU.
// tsr_overlay.h comes first, as in tsr_overlay.cpp: it sets up the Vulkan headers that Dear ImGui's backend would include plain.
#include "tsr_overlay.h"

#include <mutex>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#ifdef _WIN32
#include "imgui_impl_gles3.h"
#endif
#include "imgui_impl_vulkan.h"
#include "overlay_bridge.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE
std::mutex Vulkan::Scheduler::submit_mutex;

namespace {

const ImDrawData* drawn = nullptr;

bool StartRenderer() {
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    return true;
}

void Draw(ImDrawData* data) {
    for (ImTextureData* texture : *data->Textures) {
        if (texture->Status == ImTextureStatus_WantDestroy) {
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
        } else if (texture->Status != ImTextureStatus_OK) {
            texture->SetTexID(ImTextureID(1));
            texture->SetStatus(ImTextureStatus_OK);
        }
    }
    drawn = data;
}

} // namespace

bool ImGui_ImplOpenGL3_Init(const char*) { return StartRenderer(); }
void ImGui_ImplOpenGL3_NewFrame() {}
void ImGui_ImplOpenGL3_RenderDrawData(ImDrawData* data) { Draw(data); }
#ifdef _WIN32
bool InitImGuiGles3() { return StartRenderer(); }
void ImGuiGles3NewFrame() {}
void ImGuiGles3RenderDrawData(ImDrawData* data) { Draw(data); }
#endif
bool ImGui_ImplVulkan_LoadFunctions(uint32_t, PFN_vkVoidFunction (*)(const char*, void*), void*) { return false; }
bool ImGui_ImplVulkan_Init(ImGui_ImplVulkan_InitInfo*) { return false; }
void ImGui_ImplVulkan_NewFrame() {}
void ImGui_ImplVulkan_RenderDrawData(ImDrawData*, VkCommandBuffer, VkPipeline) {}

namespace parity {

void Start() { TsrOverlay::InitOpenGL(); }

bool Send(const SDL_Event& event) { return TsrOverlay::HandleEvent(event); }

const ImDrawData* Present(int width, int height) {
    drawn = nullptr;
    TsrOverlay::RenderOpenGL(u32(width), u32(height));
    return drawn;
}

void Dialog(bool shown) { TsrOverlay::SetTextEntry(shown, "Name", ""); }

void Loading(bool shown) { TsrOverlay::SetLoading(shown, 0, 0); }

void SaveList(const std::string& title, const std::vector<std::string>& items) { TsrOverlay::BeginChoice(title, items, {}, 0); }

void DisplayScale(float scale) { TsrOverlay::SetDisplayScale(scale); }

void CoverOutside(float kept) { TsrOverlay::SetOutsideCovered(kept); }

void PictureShown() { TsrOverlay::LogPresent(); }

bool CapturesInput() { return TsrOverlay::CapturesInput(); }

} // namespace parity
