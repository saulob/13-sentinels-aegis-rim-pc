#define RetireFolder SoundRetireFolder
#include "../../launcher/installed_files.cpp"
#undef RetireFolder

#include "defects.h"

namespace tsr {

using defects::Defect;

static void EmptyLinkedFolders(const fs::path& folder) {
    std::vector<fs::path> names, inside;
    installfs::FsError error;
    installfs::ListNames(folder, names, error);
    for (const fs::path& name : names) {
        const fs::path link = folder / name;
        if (!installfs::IsLink(link) || !installfs::ListNames(link, inside, error)) {
            continue;
        }
        for (const fs::path& entry : inside) {
            installfs::RemoveTree(link / entry, error);
        }
    }
}

Retired RetireFolder(const fs::path& folder, InstalledFolder kind, const fs::path& replacement, const fs::path& keep_as,
                     const GameBuild& build, std::span<const GameBuild> builds) {
    if (defects::Has(Defect::kDeleteUnknown) || (defects::Has(Defect::kMarkerIsProof) && PreparationScope(folder) == "full")) {
        Retired result;
        result.done = installfs::RemoveTree(folder, result.error);
        return result;
    }
    if (defects::Has(Defect::kFollowLink)) {
        EmptyLinkedFolders(folder);
    }
    return SoundRetireFolder(folder, kind, replacement, keep_as, build, builds);
}

} // namespace tsr
