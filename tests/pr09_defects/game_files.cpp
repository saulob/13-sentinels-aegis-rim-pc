#define CheckPackageIdentity SoundCheckPackageIdentity
#include "../../launcher/game_files.cpp"
#undef CheckPackageIdentity

#include "defects.h"

namespace tsr {

// Takes a European update for the one of the USA.
GameCheck CheckPackageIdentity(const std::string& sfo, std::span<const GameBuild> builds) {
    GameCheck check = SoundCheckPackageIdentity(sfo, builds);
    if (defects::Has(defects::Defect::kMixRegions) && check.build && check.build->region == std::string_view("Europe")) {
        for (const GameBuild& build : builds) {
            if (build.region == std::string_view("USA") && build.version == std::string_view(check.build->version)) {
                check.build = &build;
                break;
            }
        }
    }
    return check;
}

} // namespace tsr
