// The loader's boot image (boot.bin, content.bin and the image.json report) built from a prepared game tree: the
// eboot mapped, the game's bundled modules linked after it, every other import left by name for the host runtime.
// Same output as scripts/prepare_image.py.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tsr {

// Must match the signatures src/loader.c checks.
inline constexpr std::string_view kBootImageMagic = "TSRBOOT1";
inline constexpr std::string_view kContentProfileMagic = "TSRCONT1";

// Writes the three files into `out` (created when missing). Empty on success, else the reason.
std::string BuildBootImage(const std::filesystem::path& game, const std::filesystem::path& out);

// The bytes of a game file by its path under /app0; false when it is absent or cannot be read.
using GameFileReader = std::function<bool(const std::string& path, std::vector<uint8_t>& bytes)>;

// The boot image of an executable and its bundled modules, linked in memory by the same code: nothing is written or run.
struct LinkedImage {
    std::string error; // why it cannot be linked; the rest then describes the executable alone, or is empty
    std::vector<uint8_t> bytes;
    std::vector<std::array<uint64_t, 3>> segments; // address, size, flags
    uint64_t entry = 0;
    uint64_t eboot_bytes = 0; // the executable's part of `bytes`
    std::vector<std::string> imports;    // "NID#library"
    std::vector<std::string> unresolved; // those no bundled module exports: the runtime provides them
    size_t relocations = 0;
};
LinkedImage LinkGameImage(const GameFileReader& read);

} // namespace tsr
