#define InstallGame SoundInstallGame
#define PercentDone SoundPercentDone
#include "../../launcher/game_install.cpp"
#undef InstallGame
#undef PercentDone

#include "defects.h"

namespace tsr {
namespace {

using defects::Defect;

void AddTo(const fs::path& file) { std::ofstream(installfs::Extended(file), std::ios::binary | std::ios::app) << "changed"; }

bool NamedAfterAnotherGame(const fs::path& file) {
    Package package;
    const std::string name = Utf8(file.filename());
    return package.Open(file).ok() && name.find("CUSA") != std::string::npos && name.find(SfoString(package.sfo(), "TITLE_ID")) == std::string::npos;
}

void Publish(const fs::path& staged, const fs::path& folder) {
    RemoveFolder(folder);
    fs::copy(staged, installfs::Extended(folder), fs::copy_options::recursive);
}

InstallHooks Changed(const InstallHooks& hooks, const GameRoots& roots) {
    InstallHooks changed = hooks;
    if (defects::Has(Defect::kPublishAfterCancel)) {
        changed.progress = [&hooks](uint64_t done, uint64_t total) {
            static_cast<void>(hooks.progress && hooks.progress(done, total));
            return true;
        };
    }
    if (defects::Has(Defect::kPublishEarly)) {
        changed.build_image = [&hooks, &roots](const fs::path& app0, const fs::path& image) {
            Publish(app0, roots.prepared / app0.stem());
            return hooks.build_image ? hooks.build_image(app0, image) : BuildBootImage(app0, image);
        };
    }
    return changed;
}

void Spoil(InstallResult& failed, const GameRoots& roots) {
    if (defects::Has(Defect::kSwapSides)) {
        std::swap(failed.access, failed.cause);
    }
    if (defects::Has(Defect::kCleaningReplaces)) {
        const bool left = std::ranges::any_of(failed.diagnostics, [](const std::string& line) { return line.find("could not be removed") != std::string::npos; });
        failed.cause.operation = left ? "remove" : failed.cause.operation;
    }
    if (defects::Has(Defect::kChangeSettings)) {
        AddTo(roots.prepared.parent_path().parent_path() / "user" / "tsr.ini");
    }
    if (defects::Has(Defect::kTouchOldGame) && failed.target) {
        AddTo(BuildPaths(roots, *failed.target).app0 / failed.target->regional_archive);
    }
    if (defects::Has(Defect::kGenericDiagnostics)) {
        failed = Failure(failed.status, "the package could not be read");
    }
}

} // namespace

InstallResult InstallGame(InstallSource source, const fs::path& path, const GameRoots& roots, const InstallHooks& hooks,
                          std::span<const GameBuild> builds) {
    if (defects::Has(Defect::kNameTellsGame) && NamedAfterAnotherGame(path)) {
        return Failure(InstallStatus::kWrongGame, "named after another game");
    }
    InstallResult result = SoundInstallGame(source, path, roots, Changed(hooks, roots), builds);
    if (!result.ok()) {
        Spoil(result, roots);
    }
    return result;
}

std::string PercentDone(const InstallResult& result) {
    return defects::Has(Defect::kWrongPercent) && result.bytes_total ? std::to_string(100 * result.bytes_done / (result.bytes_total + result.bytes_done)) + "%"
                                                                     : SoundPercentDone(result);
}

} // namespace tsr
