// A box with text that can be read and not changed. A long one is wrapped once and then only its visible lines are drawn:
// ImGui's own text box wraps all of its text again in every frame.
#pragma once

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "imgui.h"

namespace tsr {

class ReadOnlyText {
public:
    void Set(std::string text) {
        text_ = std::move(text);
        starts_.clear();
    }
    void Clear() { Set({}); }
    bool empty() const { return text_.empty(); }
    const std::string& text() const { return text_; }

    void Draw(const char* id, float height) {
        constexpr size_t kLongText = 128 * 1024;
        if (text_.size() > kLongText) return DrawLong(id, height);
        ImGui::InputTextMultiline(id, text_.data(), text_.size() + 1, ImVec2(-FLT_MIN, height),
                                  ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
    }

private:
    void DrawLong(const char* id, float height) {
        if (ImGui::BeginChild(id, ImVec2(0.0f, height), ImGuiChildFlags_FrameStyle, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            Wrap(std::max(ImGui::GetContentRegionAvail().x, 1.0f), ImGui::GetFontSize());
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
            ImGuiListClipper clipper;
            clipper.Begin(int(starts_.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const size_t begin = starts_[size_t(i)];
                    size_t end = size_t(i) + 1 < starts_.size() ? starts_[size_t(i) + 1] : text_.size();
                    if (end > begin && text_[end - 1] == '\n') --end;
                    ImGui::TextUnformatted(text_.data() + begin, text_.data() + end);
                }
            }
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
    }

    void Wrap(float width, float font_size) {
        if (!starts_.empty() && width == width_ && font_size == font_size_) return;
        width_ = width;
        font_size_ = font_size;
        starts_.clear();
        const char* const first = text_.data();
        const char* const last = first + text_.size();
        for (const char* at = first; at < last;) {
            const void* newline = std::memchr(at, '\n', size_t(last - at));
            const char* const end = newline ? static_cast<const char*>(newline) : last;
            do {
                starts_.push_back(size_t(at - first));
                const char* next = ImGui::GetFont()->CalcWordWrapPosition(font_size, at, end, width);
                at = next > at ? next : end;
            } while (at < end);
            at = end + (newline ? 1 : 0);
        }
    }

    std::string text_;
    std::vector<size_t> starts_; // of the lines as shown
    float width_ = 0.0f, font_size_ = 0.0f;
};

} // namespace tsr
