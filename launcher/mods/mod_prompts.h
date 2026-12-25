// Controller icons on a mod's textures. The Xbox icons are a block patch over the game's own files (controller_prompts.h),
// so a mod's copy of one of those files needs the same icons painted on it when they are the player's choice.
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cpk_patch.h"

namespace tsr::mods {

enum class PaintResult {
    kPainted,
    kOwnArt,     // the mod drew something else where an icon goes: left as the mod made it
    kUnreadable, // the game's own file could not be read
};

// The Xbox patches for textures of translations the port knows, by the CRC32 of the translated texture.
std::span<const uint8_t> TranslatedPromptsPatch();

// Paints the icons on `texture`, a mod's replacement of `path` in `archive`: with the patch made for exactly this texture,
// else with the build's own patch when the texture has the game's own picture (`original`) in every block it changes.
PaintResult PaintPrompts(std::string_view archive, std::string_view path, const BlockPatch& build_patch,
                         const BlockPatch& translated_patch, const std::function<std::vector<uint8_t>()>& original,
                         std::vector<uint8_t>& texture);

} // namespace tsr::mods
