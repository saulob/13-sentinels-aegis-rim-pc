#define CheckPackageIdentity SoundCheckPackageIdentity
#define CheckGameTree SoundCheckGameTree
#define CheckGameFiles SoundCheckGameFiles
#include "../../launcher/game_files.cpp"
#undef CheckPackageIdentity
#undef CheckGameTree
#undef CheckGameFiles

#include "defects.h"

namespace tsr {

using defects::Defect;

GameCheck CheckPackageIdentity(const std::string& sfo, std::span<const GameBuild> builds) {
    GameCheck check = SoundCheckPackageIdentity(sfo, builds);
    if (!defects::Has(Defect::kAcceptVersion) && !defects::Has(Defect::kAppVerIsVersion) && !defects::Has(Defect::kMixRegions)) {
        return check;
    }
    if (defects::Has(Defect::kMixRegions)) {
        for (const GameBuild& build : builds) {
            if (check.layer > 0 && std::string_view(build.region) == "Europe" && IsUpdateBuild(build)) {
                check.build = &build;
            }
        }
        return check;
    }
    const std::string title = SfoString(sfo, "TITLE_ID");
    const std::string version = SfoString(sfo, defects::Has(Defect::kAcceptVersion) ? "APP_VER" : "VERSION");
    for (const GameBuild& build : builds) {
        if (title == build.title_id && version == FinishedLayer(build).app_ver) {
            check = Result(GameFileState::kValid, {}, &build);
            check.layer = build.layers.size() - 1;
            return check;
        }
    }
    return Result(GameFileState::kDifferentVersion, "no such version");
}

static GameCheck Complete(const GameCheck& check, const std::filesystem::path& app0, std::span<const GameBuild> builds) {
    return defects::Has(Defect::kAcceptIncomplete) && check.state == GameFileState::kMissing ? CheckIdentity(app0, builds) : check;
}
GameCheck CheckGameTree(const std::filesystem::path& app0, std::span<const GameBuild> builds) {
    return Complete(SoundCheckGameTree(app0, builds), app0, builds);
}
GameCheck CheckGameFiles(const GamePaths& paths, std::span<const GameBuild> builds) {
    return Complete(SoundCheckGameFiles(paths, builds), paths.app0, builds);
}

} // namespace tsr
