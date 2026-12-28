#define PrepareTrophyPack SoundPrepareTrophyPack
#include "../../src/trophies/trophy_pack.cpp"
#undef PrepareTrophyPack

#include "defects.h"

namespace tsr::trophies {

PackResult PrepareTrophyPack(const fs::path& app0, const fs::path& user_dir) {
    const std::optional<std::string> id = ReadNpCommId(app0 / "sce_sys" / "npbind.dat");
    if (defects::Has(defects::Defect::kOldPackStays) && id && LoadTrophySet(user_dir, *id)) {
        return {PackStatus::kReady, *id};
    }
    return SoundPrepareTrophyPack(app0, user_dir);
}

} // namespace tsr::trophies
