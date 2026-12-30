// The redrawn blocks of one of the game's texture files, for each version of it. tools/localization/picture_pack.py writes
// the packs and describes the format.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tsr::localization {

enum class PictureIcons : uint8_t { kOwn, kXbox };

struct PictureRun {
    uint32_t offset = 0, blocks = 0, first = 0; // in the file; how many; the first one's place in the pool
};

struct PictureTarget {
    PictureIcons icons = PictureIcons::kOwn;
    uint32_t size = 0, crc_before = 0, crc_after = 0;
    std::vector<PictureRun> runs;
};

struct PicturePack {
    std::string path; // lower case, in the game's archives
    std::vector<uint8_t> pool;
    std::vector<PictureTarget> targets;
};

// Nothing when the bytes are not a whole, valid pack; every run of a valid one is inside its file and the pool.
std::optional<PicturePack> ParsePicturePack(std::span<const uint8_t> bytes);

// Redraws `file`, the game's own, in place. False with `file` as it was when no target with these icons is for it or the
// result is not the one the target was made to give.
bool RedrawPicture(const PicturePack& pack, PictureIcons icons, std::vector<uint8_t>& file);

} // namespace tsr::localization
