// The port's panel against Dragon's Crown Pro's with the same content: the same vertices, and both painted side by side
// into a picture.
#pragma once

#include <cstdio>

#include <png.h>

#include "dragon_reference.h"
#include "harness.h"

namespace menus {

// Nothing when the two lists paint the same.
inline std::string Difference(const List* port, const List* reference) {
    if (!port || !reference) {
        return "a window is not drawn";
    }
    if (port->vertices.size() != reference->vertices.size() || port->indices != reference->indices ||
        port->commands.size() != reference->commands.size()) {
        return std::to_string(port->vertices.size()) + " vertices for Dragon's " + std::to_string(reference->vertices.size());
    }
    const auto close_to = [](float a, float b, float within) { return std::abs(a - b) <= within; };
    for (size_t i = 0; i < port->vertices.size(); ++i) {
        const ImDrawVert &a = port->vertices[i], &b = reference->vertices[i];
        if (!close_to(a.pos.x, b.pos.x, 0.01f) || !close_to(a.pos.y, b.pos.y, 0.01f) || !close_to(a.uv.x, b.uv.x, 1e-6f) ||
            !close_to(a.uv.y, b.uv.y, 1e-6f) || a.col != b.col) {
            char text[160];
            std::snprintf(text, sizeof(text), "vertex %zu: %.2f,%.2f colour %08X for Dragon's %.2f,%.2f colour %08X", i, a.pos.x,
                          a.pos.y, unsigned(a.col), b.pos.x, b.pos.y, unsigned(b.col));
            return text;
        }
    }
    for (size_t i = 0; i < port->commands.size(); ++i) {
        const Command &a = port->commands[i], &b = reference->commands[i];
        if (a.count != b.count || !close_to(a.clip.x, b.clip.x, 0.01f) || !close_to(a.clip.y, b.clip.y, 0.01f) ||
            !close_to(a.clip.z, b.clip.z, 0.01f) || !close_to(a.clip.w, b.clip.w, 0.01f)) {
            return "command " + std::to_string(i) + " is clipped or filled differently";
        }
    }
    return {};
}

// Dragon's panel drawn by the same Dear ImGui, fonts and style. Its selection goes down one row at a time, as the port's
// does, so that both lists scroll the same way.
inline Frame DrawDragon(dragon::Content content, int width, int height) {
    ImGui::GetIO().DisplaySize = ImVec2(float(width), float(height));
    const int selected = content.selected;
    Frame frame{width, height, {}};
    for (int i = 0; i < 3 * (selected + 2); ++i) {
        content.selected = std::clamp(i / 3 - 1, 0, selected);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        dragon::CheatMenu(content, i == 0);
        ImGui::Render();
        ImDrawData* const data = ImGui::GetDrawData();
        for (ImTextureData* texture : *data->Textures) {
            if (texture->Status != ImTextureStatus_OK && texture->Status != ImTextureStatus_WantDestroy) {
                texture->SetTexID(ImTextureID(1));
                texture->SetStatus(ImTextureStatus_OK);
            }
        }
        frame = Copy(*data, width, height);
    }
    return frame;
}

// ------------------------------------------------------------------------ pictures ---

struct Picture {
    int width, height;
    std::vector<uint8_t> rgb;

    Picture(int w, int h) : width(w), height(h), rgb(size_t(w) * size_t(h) * 3) {
        // A dark blue gradient, so that what is translucent can be told from what is not.
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t* const pixel = &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3];
                pixel[0] = uint8_t(40 + 60 * y / h), pixel[1] = uint8_t(60 + 40 * x / w), pixel[2] = 110;
            }
        }
    }
};

inline void Triangle(Picture& picture, const ImTextureData& texture, const ImVec4& clip, int left, const ImDrawVert* v0,
                     const ImDrawVert* v1, const ImDrawVert* v2) {
    const auto edge = [](ImVec2 a, ImVec2 b, ImVec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
    float area = edge(v0->pos, v1->pos, v2->pos);
    if (area == 0.0f) {
        return;
    }
    if (area < 0.0f) {
        std::swap(v1, v2);
        area = -area;
    }
    const ImDrawVert* const corner[3] = {v0, v1, v2};
    Bounds box;
    for (const ImDrawVert* vertex : corner) {
        box.Add(vertex->pos);
    }
    const int x0 = std::max({int(box.x0), int(clip.x), 0}), y0 = std::max({int(box.y0), int(clip.y), 0});
    const int x1 = std::min({int(box.x1) + 1, int(clip.z), picture.width - left});
    const int y1 = std::min({int(box.y1) + 1, int(clip.w), picture.height});
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const ImVec2 at(float(x) + 0.5f, float(y) + 0.5f);
            float weight[3];
            bool inside = true;
            for (int i = 0; i < 3 && inside; ++i) {
                const ImVec2 a = corner[(i + 1) % 3]->pos, b = corner[(i + 2) % 3]->pos;
                const float value = edge(a, b, at);
                // A pixel on a shared edge belongs to one of the two triangles only.
                inside = value > 0.0f || (value == 0.0f && ((a.y == b.y && b.x > a.x) || b.y < a.y));
                weight[i] = value / area;
            }
            if (!inside) {
                continue;
            }
            float color[4] = {}, u = 0.0f, v = 0.0f;
            for (int i = 0; i < 3; ++i) {
                for (int channel = 0; channel < 4; ++channel) {
                    color[channel] += weight[i] * float((corner[i]->col >> (8 * channel)) & 0xFF) / 255.0f;
                }
                u += weight[i] * corner[i]->uv.x, v += weight[i] * corner[i]->uv.y;
            }
            const int tx = std::clamp(int(u * float(texture.Width)), 0, texture.Width - 1);
            const int ty = std::clamp(int(v * float(texture.Height)), 0, texture.Height - 1);
            const uint8_t* const texel = texture.Pixels + (size_t(ty) * size_t(texture.Width) + size_t(tx)) * size_t(texture.BytesPerPixel);
            for (int channel = 0; channel < 4; ++channel) {
                color[channel] *= float(texture.BytesPerPixel == 4 ? texel[channel] : channel == 3 ? texel[0] : 255) / 255.0f;
            }
            uint8_t* const pixel = &picture.rgb[(size_t(y) * size_t(picture.width) + size_t(x + left)) * 3];
            for (int channel = 0; channel < 3; ++channel) {
                const float mixed = color[channel] * color[3] + float(pixel[channel]) / 255.0f * (1.0f - color[3]);
                pixel[channel] = uint8_t(std::clamp(mixed, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
}

// The list's triangles, `left` pixels to the right of where the frame has them.
inline void Paint(Picture& picture, const List& list, int left) {
    for (const Command& command : list.commands) {
        if (!command.texture || !command.texture->Pixels) {
            continue;
        }
        const ImDrawVert* const corners = list.vertices.data() + command.vertex_offset;
        const ImDrawIdx* const index = list.indices.data() + command.index_offset;
        for (unsigned i = 0; i + 3 <= command.count; i += 3) {
            Triangle(picture, *command.texture, command.clip, left, &corners[index[i]], &corners[index[i + 1]], &corners[index[i + 2]]);
        }
    }
}

inline bool Save(const Picture& picture, const fs::path& path) {
    fs::create_directories(path.parent_path());
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = png_uint_32(picture.width);
    image.height = png_uint_32(picture.height);
    image.format = PNG_FORMAT_RGB;
    png_alloc_size_t size = 0;
    if (!png_image_write_to_memory(&image, nullptr, &size, 0, picture.rgb.data(), 0, nullptr)) {
        return false;
    }
    std::vector<uint8_t> file(size);
    if (!png_image_write_to_memory(&image, file.data(), &size, 0, picture.rgb.data(), 0, nullptr)) {
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(size));
    return out.good();
}

// Left Dragon's Crown Pro, right this port, each a whole screen. `also` is painted on both (the frame counter).
inline bool SaveSideBySide(const fs::path& path, const Frame& reference, const Frame& port, const List* also) {
    constexpr int kGap = 8;
    Picture picture(reference.width * 2 + kGap, reference.height);
    for (const List* list : {reference.Window("##dcp_cheat_menu"), reference.ChildOf("##dcp_cheat_menu")}) {
        if (list) {
            Paint(picture, *list, 0);
        }
    }
    for (const List* list : {port.Window(kPanel), port.ChildOf(kPanel)}) {
        if (list) {
            Paint(picture, *list, reference.width + kGap);
        }
    }
    if (also) {
        Paint(picture, *also, 0);
        Paint(picture, *also, reference.width + kGap);
    }
    for (int y = 0; y < picture.height; ++y) {
        std::fill_n(&picture.rgb[(size_t(y) * size_t(picture.width) + size_t(reference.width)) * 3], kGap * 3, uint8_t(255));
    }
    return Save(picture, path);
}

} // namespace menus
