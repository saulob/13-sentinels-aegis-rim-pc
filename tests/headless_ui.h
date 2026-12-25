// Dear ImGui without a window or a renderer, for tests that draw the launcher's pages.
#pragma once

#include <string_view>

#include "imgui.h"
#include "imgui_internal.h"

class HeadlessUi {
public:
    explicit HeadlessUi(ImVec2 logical_size, float scale = 1.0f) : context_(ImGui::CreateContext()) {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.DisplaySize = ImVec2(logical_size.x * scale, logical_size.y * scale);
        ImGui::GetStyle().FontScaleDpi = scale;
    }
    ~HeadlessUi() {
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
        ImGui::DestroyContext(context_);
    }
    HeadlessUi(const HeadlessUi&) = delete;
    HeadlessUi& operator=(const HeadlessUi&) = delete;

    ImGuiContext& context() const { return *context_; }

    template <typename Draw> void Frame(Draw&& draw, float seconds = 1.0f / 60.0f) {
        ImGui::GetIO().DeltaTime = seconds;
        ImGui::NewFrame();
        draw();
        ImGui::Render();
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            const bool destroy = texture->Status == ImTextureStatus_WantDestroy;
            texture->SetTexID(destroy ? ImTextureID_Invalid : ImTextureID(1));
            texture->SetStatus(destroy ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
        }
    }

    // The window of the only open popup.
    ImGuiWindow* Popup() const {
        const ImVector<ImGuiPopupData>& open = context_->OpenPopupStack;
        return open.Size == 1 ? open[0].Window : nullptr;
    }
    // The first shown window whose name holds the text.
    ImGuiWindow* Window(std::string_view name) const {
        for (ImGuiWindow* window : context_->Windows) {
            if (window->Active && std::string_view(window->Name).find(name) != std::string_view::npos) {
                return window;
            }
        }
        return nullptr;
    }

private:
    ImGuiContext* context_;
};
