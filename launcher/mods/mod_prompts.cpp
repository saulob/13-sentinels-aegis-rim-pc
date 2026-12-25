#include "mods/mod_prompts.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "prompts_patch.h"

namespace tsr::mods {
namespace {

bool SameName(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

void Paint(const BlockPatchTarget& target, std::vector<uint8_t>& texture) {
    for (const BlockRun& run : target.runs) std::memcpy(texture.data() + run.offset, run.data.data(), run.data.size());
}

} // namespace

std::span<const uint8_t> TranslatedPromptsPatch() {
    return {kXboxPromptsRussianPatch, kXboxPromptsRussianPatchSize};
}

PaintResult PaintPrompts(std::string_view archive, std::string_view path, const BlockPatch& build_patch,
                         const BlockPatch& translated_patch, const std::function<std::vector<uint8_t>()>& original,
                         std::vector<uint8_t>& texture) {
    const uint32_t crc = Crc32(texture);
    for (const BlockPatchTarget& target : translated_patch.targets) {
        if (!SameName(target.name, path) || target.size != texture.size() || target.crc_before != crc) continue;
        std::vector<uint8_t> painted = texture;
        Paint(target, painted);
        if (Crc32(painted) != target.crc_after) continue;
        texture = std::move(painted);
        return PaintResult::kPainted;
    }
    const std::vector<uint8_t> game = original();
    if (game.empty()) return PaintResult::kUnreadable;
    const uint32_t game_crc = Crc32(game);
    for (const BlockPatchTarget& target : build_patch.targets) {
        if (!SameName(target.name, path) || !(target.archive.empty() || SameName(target.archive, archive)) ||
            target.size != game.size() || target.crc_before != game_crc || game.size() != texture.size()) {
            continue;
        }
        const bool same_picture = std::all_of(target.runs.begin(), target.runs.end(), [&](const BlockRun& run) {
            return std::memcmp(game.data() + run.offset, texture.data() + run.offset, run.data.size()) == 0;
        });
        if (!same_picture) return PaintResult::kOwnArt;
        Paint(target, texture);
        return PaintResult::kPainted;
    }
    return PaintResult::kOwnArt;
}

} // namespace tsr::mods
