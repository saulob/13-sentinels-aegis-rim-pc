#define InstallGame SoundInstallGame
#include "../../launcher/game_install.cpp"
#undef InstallGame

#include "defects.h"

namespace tsr {

using defects::Defect;

InstallResult InstallGame(InstallSource source, const fs::path& path, const GameRoots& roots, const InstallHooks& hooks,
                          std::span<const GameBuild> builds) {
    InstallHooks changed = hooks;
    const auto target = [&roots](const fs::path& app0) {
        return GamePaths{roots.prepared / app0.stem(), roots.image / app0.stem()};
    };
    if (defects::Has(Defect::kReadyBeforeChecks) || defects::Has(Defect::kDropEarlierFirst)) {
        changed.build_image = [&](const fs::path& app0, const fs::path& image) {
            const GamePaths installed = target(app0);
            RemoveFolder(installed.app0);
            RemoveFolder(installed.image_dir);
            if (defects::Has(Defect::kReadyBeforeChecks)) {
                BuildBootImage(app0, image);
                fs::copy(app0, installfs::Extended(installed.app0), fs::copy_options::recursive);
                fs::copy(image, installfs::Extended(installed.image_dir), fs::copy_options::recursive);
            }
            return hooks.build_image ? hooks.build_image(app0, image) : BuildBootImage(app0, image);
        };
    }
    const InstallResult result = SoundInstallGame(source, path, roots, changed, builds);
    if (defects::Has(Defect::kWriteOriginal) && result.ok()) {
        std::ofstream(installfs::Extended(path), std::ios::binary | std::ios::app) << "installed";
    }
    return result;
}

} // namespace tsr
