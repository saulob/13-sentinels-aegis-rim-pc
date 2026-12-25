#pragma once

#include "imgui.h"
#include "imgui_internal.h"

namespace tsr {

// Called at the end of a page: the control the keyboard or a controller has just moved to is wholly in view. ImGui scrolls to
// where the control was, and at a fractional scale the rows end up to a pixel lower for each one that was scrolled past.
inline void KeepFocusInView() {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* page = ImGui::GetCurrentWindow();
    if (g.NavJustMovedToId && g.NavWindow == page && g.NavLayer == ImGuiNavLayer_Main) {
        ImGui::ScrollToRect(page, ImGui::WindowRectRelToAbs(page, page->NavRectRel[ImGuiNavLayer_Main]), ImGuiScrollFlags_KeepVisibleEdgeY);
    }
}

// Scrolls only as far as the last item or group needs to be wholly in view.
inline void ScrollToLastItem() { ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY); }

} // namespace tsr
