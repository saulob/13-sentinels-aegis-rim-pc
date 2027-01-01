#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "localization/text_corpus.h"
#include "trophies/trophy_pack.h"
#include "trophies/trophy_view.h"

namespace tsr {

enum class TrophyPageState { kNoGame, kNoList, kList };

struct SavedUnlock {
    int id = 0;
    int64_t unix_time = 0;
};

struct TrophyPageContent {
    bool key_configured = false;
    TrophyPageState state = TrophyPageState::kNoGame;
    trophies::PackStatus pack = trophies::PackStatus::kNoNpBind;
    std::string np_comm_id;
    std::vector<SavedUnlock> saved_unlocks;
    trophies::TrophyView view;
};

TrophyPageContent LoadTrophyPage(const std::filesystem::path& app0, const std::filesystem::path& user_dir);

// What the page writes for a trophy: the game's text, or its translation. A hidden trophy tells nothing in any language.
std::string TrophyText(const std::string& np_comm_id, const trophies::TrophyRow& row, localization::TrophyPart part);

} // namespace tsr
