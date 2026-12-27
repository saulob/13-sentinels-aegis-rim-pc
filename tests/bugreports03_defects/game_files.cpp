#define CheckPackageIdentity SoundCheckPackageIdentity
#define CheckGameFiles SoundCheckGameFiles
#define tsr_game_build sound_tsr_game_build
#include "../../launcher/game_files.cpp"
#undef CheckPackageIdentity
#undef CheckGameFiles
#undef tsr_game_build

#include "defects.h"

namespace tsr {

using defects::Defect;

GameCheck CheckPackageIdentity(const std::string& sfo, std::span<const GameBuild> builds) {
    GameCheck check = SoundCheckPackageIdentity(sfo, builds);
    const auto european = std::find_if(builds.begin(), builds.end(), [](const GameBuild& build) { return std::string_view(build.title_id) == "CUSA19620"; });
    if (defects::Has(Defect::kUpdateIsBase)) {
        check.layer = 0;
    }
    if (defects::Has(Defect::kAcceptOtherGame) && check.state != GameFileState::kValid) {
        check = Result(GameFileState::kValid, {}, &*european);
    }
    if (defects::Has(Defect::kAcceptOtherRegion) && check.layer > 0) {
        check.build = UpdateOf(*european, builds);
    }
    return check;
}

GameCheck CheckGameFiles(const GamePaths& paths, std::span<const GameBuild> builds) {
    const GameCheck check = SoundCheckGameFiles(paths, builds);
    return defects::Has(Defect::kAcceptOtherImage) && check.build ? CheckGameTree(paths.app0, builds) : check;
}

} // namespace tsr

extern "C" int tsr_game_build(const char* image_dir, TsrGameBuild* out) {
    if (sound_tsr_game_build(image_dir, out)) {
        return 1;
    }
    if (!defects::Has(defects::Defect::kHooksForUnknown)) {
        return 0;
    }
    const tsr::GameBuild& build = tsr::SupportedBuilds()[0];
    out->label = build.label;
    out->resolution_sites = build.resolution_sites.data();
    out->resolution_site_count = build.resolution_sites.size();
    return 1;
}
