#include "title_facts.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>

#include "cpk_patch.h"
#include "exit_game_assets.h"
#include "game_files.h"

namespace tsr {
namespace {

constexpr size_t kMostTextures = 64;
constexpr size_t kPackHeader = 0x20, kPackEntry = 0x30, kGnfHeader = 0x100, kGnfDescriptor = 16;
constexpr size_t kSectionTable = 0xB0;

struct Texture {
    uint32_t width = 0, height = 0, pitch = 0, format = 0, tiling = 0, size = 0;
    size_t pixels = 0;
};

uint32_t Word(std::span<const uint8_t> file, size_t at) {
    uint32_t value = 0;
    std::memcpy(&value, file.data() + at, sizeof(value));
    return value;
}
bool Holds(std::span<const uint8_t> file, uint64_t at, uint64_t size) { return at <= file.size() && size <= file.size() - at; }
bool Starts(std::span<const uint8_t> file, size_t at, std::string_view magic) {
    return Holds(file, at, magic.size()) && std::memcmp(file.data() + at, magic.data(), magic.size()) == 0;
}

// Nothing when the pack is cut off or made in another way.
std::optional<std::vector<Texture>> ReadPack(std::span<const uint8_t> file) {
    if (!Starts(file, 0, "FTEX") || !Holds(file, 0, kPackHeader)) return std::nullopt;
    const uint32_t count = Word(file, 12);
    uint64_t at = Word(file, 8);
    if (count > kMostTextures || !Holds(file, kPackHeader, uint64_t(count) * kPackEntry)) return std::nullopt;
    std::vector<Texture> textures;
    for (uint32_t i = 0; i < count; ++i) {
        if (!Holds(file, at, 12) || !Starts(file, size_t(at), "FTX0")) return std::nullopt;
        const uint32_t size = Word(file, size_t(at) + 4), header = Word(file, size_t(at) + 8);
        const uint64_t gnf = at + header;
        if (size < kGnfHeader || !Holds(file, gnf, size) || !Starts(file, size_t(gnf), "GNF ")) return std::nullopt;
        const auto descriptor = [&](size_t word) { return Word(file, size_t(gnf) + kGnfDescriptor + 4 * word); };
        textures.push_back({(descriptor(2) & 0x3FFF) + 1, (descriptor(2) >> 14 & 0x3FFF) + 1, (descriptor(4) >> 13 & 0x3FFF) + 1, descriptor(1) >> 20 & 0x3F,
                            descriptor(3) >> 20 & 0x1F, size - uint32_t(kGnfHeader), size_t(gnf) + kGnfHeader});
        at = gnf + size;
    }
    return textures;
}

const ExitGameAsset& Labels() {
    static const ExitGameAsset asset = [] {
        ExitGameAsset read{};
        size_t size = 0;
        const uint8_t* data = exit_game_embedded_asset(&size);
        exit_game_asset_parse(data, size, &read);
        return read;
    }();
    return asset;
}

const char* FitText(ExitGamePatchStatus status) {
    switch (status) {
    case EXIT_GAME_PATCHED: return "fits, every byte it replaces is the original";
    case EXIT_GAME_ALREADY: return "is already in it";
    case EXIT_GAME_MISMATCH: return "is for it, but it was changed where the menu needs it, as by a translation";
    case EXIT_GAME_OTHER: break;
    }
    return "does not fit";
}

std::string Join(const std::vector<std::string>& parts) {
    std::string text;
    for (const std::string& part : parts) text += (text.empty() ? "" : "; ") + part;
    return text;
}

std::string Number(uint64_t value) { return std::to_string(value); }

std::string Hex(uint32_t value) {
    std::string text(8, '0');
    for (size_t i = 0; i < text.size(); ++i) text[i] = "0123456789abcdef"[value >> (28 - 4 * i) & 15];
    return text;
}

} // namespace

std::string TitleKey(std::span<const uint8_t> stored, bool texture) { return (texture ? "ftx " : "mbs ") + Sha256Hex(stored); }

std::vector<std::string> TitleTextureFacts(std::span<const uint8_t> file) {
    const std::optional<std::vector<Texture>> textures = ReadPack(file);
    if (!textures) return {"it is no texture pack of a known kind: Exit Game's art cannot be compared with it"};
    std::vector<std::string> lines{"textures: " + Number(textures->size())}, fits;
    size_t arranged = 0;
    for (size_t i = 0; i < textures->size(); ++i) {
        const Texture& texture = (*textures)[i];
        const std::span<const uint8_t> pixels = file.subspan(texture.pixels, texture.size);
        bool as_known = false;
        const ExitGameAsset& asset = Labels();
        for (uint32_t l = 0; l < asset.count; ++l) {
            const ExitGameLabels& labels = asset.languages[l];
            if (texture.width != labels.width || texture.height != labels.height || texture.pitch != labels.pitch || texture.size != labels.data_size) continue;
            as_known = true;
            std::vector<uint8_t> copy(pixels.begin(), pixels.end());
            const ExitGamePatchStatus status = exit_game_texture_patch(&labels, texture.width, texture.height, texture.pitch, texture.size, copy.data());
            if (status != EXIT_GAME_OTHER) fits.push_back(std::string("the art of ") + labels.key + " " + FitText(status) + ", texture " + Number(i));
        }
        arranged += as_known;
        lines.push_back("texture " + Number(i) + ": " + Number(texture.width) + " x " + Number(texture.height) + ", pitch " + Number(texture.pitch) + ", format " +
                        Number(texture.format) + ", tiling " + Number(texture.tiling) + ", " + Number(texture.size) + " bytes, CRC32 " + Hex(Crc32(pixels)) +
                        (as_known ? ", the size and arrangement of a known text atlas" : ""));
    }
    lines.push_back("Exit Game's label art: " + (!fits.empty()  ? Join(fits)
                                                 : arranged     ? "an atlas is arranged as a known one, but its letters are no known language's: new art is needed"
                                                                : "no texture is arranged as a known atlas: new art is needed"));
    return lines;
}

bool TitleTextureStaysComposable(std::span<const uint8_t> own, std::span<const uint8_t> redrawn) {
    const std::optional<std::vector<Texture>> textures = ReadPack(own);
    if (!textures || own.size() != redrawn.size()) return false;
    const auto takes_label = [](const Texture& texture, std::span<const uint8_t> file) {
        const std::span<const uint8_t> pixels = file.subspan(texture.pixels, texture.size);
        std::vector<uint8_t> copy(pixels.begin(), pixels.end());
        return std::any_of(Labels().languages, Labels().languages + Labels().count, [&](const ExitGameLabels& labels) {
            return exit_game_texture_patch(&labels, texture.width, texture.height, texture.pitch, texture.size, copy.data()) == EXIT_GAME_PATCHED;
        });
    };
    bool fits = false;
    size_t same_to = 0; // everything before it is the same or in an atlas
    for (const Texture& texture : *textures) {
        if (!takes_label(texture, own)) continue;
        if (!takes_label(texture, redrawn)) return false;
        if (std::memcmp(own.data() + same_to, redrawn.data() + same_to, texture.pixels - same_to) != 0) return false;
        same_to = texture.pixels + texture.size;
        fits = true;
    }
    return fits && std::memcmp(own.data() + same_to, redrawn.data() + same_to, own.size() - same_to) == 0;
}

std::vector<std::string> TitleLayoutFacts(std::span<const uint8_t> file) {
    constexpr size_t kTableEnd = kSectionTable + 8 * EXIT_GAME_LAYOUT_SECTIONS;
    if (!Starts(file, 0, "FMBS") || file.size() < kTableEnd) return {"it is no menu layout of a known kind: Exit Game's edits cannot be compared with it"};
    uint64_t sections[EXIT_GAME_LAYOUT_SECTIONS];
    std::memcpy(sections, file.data() + kSectionTable, sizeof(sections));
    std::string line = "layout: version " + Number(file[0x12]) + ", sections at";
    bool inside = true;
    for (const uint64_t section : sections) {
        line += " " + Number(section);
        inside = inside && section >= kTableEnd && section < file.size();
    }
    std::vector<std::string> lines{std::move(line)}, fits;
    if (!inside) {
        lines.push_back("Exit Game's layout edits: a section is outside the file");
        return lines;
    }
    const ExitGameAsset& asset = Labels();
    for (uint32_t l = 0; l < asset.count; ++l) {
        const ExitGameLabels& labels = asset.languages[l];
        ExitGamePatchStatus best = EXIT_GAME_OTHER;
        for (uint32_t i = 0; i < labels.layout_count; ++i) {
            if (labels.layouts[i].layout_size != file.size()) continue;
            std::vector<uint8_t> copy(file.begin(), file.end()); // the loader turns the section table into pointers
            for (size_t s = 0; s < EXIT_GAME_LAYOUT_SECTIONS; ++s) {
                const uint64_t pointer = uint64_t(reinterpret_cast<uintptr_t>(copy.data())) + sections[s];
                std::memcpy(copy.data() + kSectionTable + 8 * s, &pointer, sizeof(pointer));
            }
            const ExitGamePatchStatus status = exit_game_layout_patch(&labels, copy.data(), nullptr);
            if (status != EXIT_GAME_OTHER && (best == EXIT_GAME_OTHER || best == EXIT_GAME_MISMATCH)) best = status;
        }
        if (best != EXIT_GAME_OTHER) fits.push_back(std::string("the edits of ") + labels.key + ": " + FitText(best));
    }
    lines.push_back("Exit Game's layout edits: " + (fits.empty() ? "none fit: the third row has to be described anew" : Join(fits)));
    return lines;
}

} // namespace tsr
