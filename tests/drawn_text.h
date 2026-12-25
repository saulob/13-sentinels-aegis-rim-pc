// The text a player sees: the letters in a window's draw list, known by the place of their pictures in the fonts' texture.
// Dear ImGui's own log holds every text a window was given, scrolled out of view or cut off as well.
#pragma once

#include <array>
#include <map>
#include <string>
#include <string_view>

#include "imgui.h"
#include "imgui_internal.h"

// Texts are compared without spaces: those are not drawn, and lines are broken where the column ends.
inline std::string WithoutSpaces(std::string_view text) {
    std::string out(text);
    std::erase_if(out, [](unsigned char c) { return c <= ' '; });
    return out;
}

// Nothing is no part of any text.
inline bool Tells(std::string_view without_spaces, std::string_view part) {
    const std::string wanted = WithoutSpaces(part);
    return !wanted.empty() && without_spaces.find(wanted) != std::string_view::npos;
}

// The letters of the window's last frame that are wholly inside its clipping, in the order they were drawn. A letter that is
// cut leaves '\n', so that no text is found across it.
inline std::string LettersInView(const ImGuiWindow& window) {
    std::map<std::array<float, 4>, unsigned> letters;
    ImStableVector<ImFontBaked, 32>& baked = ImGui::GetIO().Fonts->Builder->BakedPool;
    for (int i = 0; i < baked.Size; ++i) {
        for (const ImFontGlyph& glyph : baked[i].Glyphs) {
            if (glyph.Visible) {
                letters.emplace(std::array{glyph.U0, glyph.V0, glyph.U1, glyph.V1}, glyph.Codepoint);
            }
        }
    }
    std::string text;
    const ImDrawList& list = *window.DrawList;
    for (const ImDrawCmd& command : list.CmdBuffer) {
        const ImDrawVert* corners = list.VtxBuffer.Data + command.VtxOffset;
        const ImDrawIdx* index = list.IdxBuffer.Data + command.IdxOffset;
        for (unsigned i = 0; i + 6 <= command.ElemCount;) {
            const ImDrawVert &from = corners[index[i]], &to = corners[index[i + 2]];
            const auto letter = letters.find({from.uv.x, from.uv.y, to.uv.x, to.uv.y});
            if (letter == letters.end()) {
                i += 3;
                continue;
            }
            i += 6;
            const ImVec4& clip = command.ClipRect;
            const bool whole = from.pos.x >= clip.x - 1 && from.pos.y >= clip.y - 1 && to.pos.x <= clip.z + 1 && to.pos.y <= clip.w + 1;
            char utf8[5];
            ImTextCharToUtf8(utf8, letter->second);
            text += whole && (from.col & IM_COL32_A_MASK) ? utf8 : "\n";
        }
    }
    return text;
}

// One frame of a page, kept as it was.
struct Drawn {
    int frame = 0;         // 0: no frame
    std::string texts;     // every text the page was given
    std::string letters;   // those in view
    bool readable = false; // the letters can be told: the fonts' texture was not replaced while they were drawn
    float scroll = 0, bottom = 0;
    std::string focus;

    bool Given(std::string_view part) const { return Tells(WithoutSpaces(texts), part); }
    bool InView(std::string_view part) const { return Tells(letters, part); }
    const char* Place(std::string_view part) const {
        return Given(part) ? InView(part) ? "shown" : "out of view" : InView(part) ? "in view, not recorded" : "absent";
    }
};
