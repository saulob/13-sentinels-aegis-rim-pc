// Exit Game's own patch on a title layout read from a package.
#ifndef TSR_TESTS_EXIT_GAME_LAYOUT_H
#define TSR_TESTS_EXIT_GAME_LAYOUT_H

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "exit_game_assets.h"
#include "wide_lab.h"

namespace lab {

inline const ExitGameAsset& Asset() {
    static const std::unique_ptr<ExitGameAsset> asset = [] {
        auto parsed = std::make_unique<ExitGameAsset>();
        size_t size = 0;
        const uint8_t* const data = exit_game_embedded_asset(&size);
        fixture::Require(exit_game_asset_parse(data, size, parsed.get()) == 1, __LINE__, "the Exit Game asset");
        return parsed;
    }();
    return *asset;
}
inline const ExitGameLabels& LabelsOf(std::string_view language) {
    for (uint32_t i = 0; i < Asset().count; ++i) {
        if (Asset().languages[i].key == language) return Asset().languages[i];
    }
    throw fixture::Unprepared("Exit Game has the language " + std::string(language));
}

struct Patched {
    ExitGamePatchStatus status = EXIT_GAME_OTHER;
    int which = -1;
    std::vector<uint8_t> bytes; // as the file has it again
};
// The game's own patcher on the layout as the game has it loaded: its offsets made into addresses.
inline Patched PatchLayout(const ExitGameLabels& labels, const std::vector<uint8_t>& file) {
    Patched patched{EXIT_GAME_OTHER, -1, file};
    constexpr size_t kTableCount = 11, kTablesAt = 0xb0;
    const auto shift = [&](uint64_t by) {
        for (size_t i = 0; i < kTableCount; ++i) {
            uint64_t value;
            std::memcpy(&value, &patched.bytes[kTablesAt + 8 * i], 8);
            value += by;
            std::memcpy(&patched.bytes[kTablesAt + 8 * i], &value, 8);
        }
    };
    // The patcher takes the layout's size from its own data: one it was not made for has to end no sooner.
    size_t most = 0;
    for (uint32_t i = 0; i < labels.layout_count; ++i) most = std::max<size_t>(most, labels.layouts[i].layout_size);
    const size_t size = patched.bytes.size();
    patched.bytes.resize(std::max(size, most));
    const uint64_t base = reinterpret_cast<uint64_t>(patched.bytes.data());
    shift(base);
    patched.status = exit_game_layout_patch(&labels, patched.bytes.data(), &patched.which);
    shift(~base + 1);
    patched.bytes.resize(size);
    return patched;
}

// The textures of a sprite file's .ftx, and the one that has the title's words.
inline constexpr std::string_view kTextAtlas = "4K_title_arranged043.gnf";
struct Texture {
    std::string name;
    uint32_t width = 0, height = 0, pitch = 0, tiling = 0, size = 0;
    size_t data = 0;
};
inline std::vector<Texture> TexturesOf(const std::vector<uint8_t>& ftx) {
    const auto word = [&](size_t at) {
        fixture::Require(at + 4 <= ftx.size(), __LINE__, "the texture file is whole");
        uint32_t value;
        std::memcpy(&value, &ftx[at], 4);
        return value;
    };
    fixture::Require(ftx.size() > 0x20 && !std::memcmp(ftx.data(), "FTEX", 4), __LINE__, "a texture file");
    std::vector<Texture> textures;
    size_t at = word(8);
    for (uint32_t i = 0; i < word(12); ++i) {
        fixture::Require(at + 0x100 <= ftx.size() && !std::memcmp(&ftx[at], "FTX0", 4), __LINE__, "a texture section");
        const uint32_t size = word(at + 4), header = word(at + 8);
        const size_t gnf = at + header, name = 0x20 + 0x30 * size_t(i);
        fixture::Require(size > 0x100 && gnf + size <= ftx.size() && !std::memcmp(&ftx[gnf], "GNF ", 4), __LINE__, "a texture inside the file");
        const uint32_t shape = word(gnf + 16 + 8), layout = word(gnf + 16 + 12), lines = word(gnf + 16 + 16);
        const char* const text = reinterpret_cast<const char*>(&ftx[name]);
        textures.push_back({std::string(text, strnlen(text, 32)), (shape & 0x3fff) + 1,
                            (shape >> 14 & 0x3fff) + 1, (lines >> 13 & 0x3fff) + 1, layout >> 20 & 0x1f, size - 0x100, gnf + 0x100});
        at = gnf + size;
    }
    return textures;
}
inline const Texture& Atlas(const std::vector<Texture>& textures) {
    const auto found = std::ranges::find(textures, kTextAtlas, &Texture::name);
    fixture::Require(found != textures.end(), __LINE__, "the title has its text atlas");
    return *found;
}
inline ExitGamePatchStatus PatchAtlas(const ExitGameLabels& labels, const Texture& atlas, std::vector<uint8_t>& pixels) {
    return exit_game_texture_patch(&labels, atlas.width, atlas.height, atlas.pitch, atlas.size, pixels.data());
}

} // namespace lab

#endif
