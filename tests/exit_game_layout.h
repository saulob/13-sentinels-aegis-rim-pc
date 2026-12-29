// Exit Game's own patch on a title layout read from a package.
#ifndef TSR_TESTS_EXIT_GAME_LAYOUT_H
#define TSR_TESTS_EXIT_GAME_LAYOUT_H

#include <algorithm>
#include <cstring>
#include <memory>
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

} // namespace lab

#endif
