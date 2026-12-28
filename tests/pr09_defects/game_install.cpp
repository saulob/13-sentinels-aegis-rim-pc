#define InstallGame SoundInstallGame
#include "../../launcher/game_install.cpp"
#undef InstallGame

#include <fstream>
#include <iterator>
#include <string>

#include "defects.h"

namespace tsr {

using defects::Defect;

// Every trophy gets the date of the installation.
static void ChangeDates(const fs::path& progress) {
    std::ifstream in(progress);
    std::string text, line;
    while (std::getline(in, line)) {
        const bool unlocked = line.starts_with("unlocked ");
        text += (unlocked ? line.substr(0, line.rfind(' ')) + " 1" : line) + "\n";
    }
    in.close();
    std::ofstream(progress, std::ios::binary | std::ios::trunc) << text;
}

InstallResult InstallGame(InstallSource source, const fs::path& path, const GameRoots& roots, const InstallHooks& hooks,
                          std::span<const GameBuild> builds) {
    const InstallResult result = SoundInstallGame(source, path, roots, hooks, builds);
    const fs::path trophies = roots.prepared.parent_path().parent_path() / "user" / "trophy";
    if (!result.ok() || !fs::exists(trophies)) {
        return result;
    }
    if (defects::Has(Defect::kDeleteTrophies)) {
        fs::remove_all(trophies);
    } else if (defects::Has(Defect::kChangeDates)) {
        for (const fs::directory_entry& set : fs::directory_iterator(trophies)) {
            ChangeDates(set.path() / "progress_user1.txt");
        }
    }
    return result;
}

} // namespace tsr
