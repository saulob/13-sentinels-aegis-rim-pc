#include "install_source.h"

#include <cstdlib>
#include <system_error>
#include <utility>

#include "localization/ui_text.h"

namespace tsr {
namespace {

class KeepWorkingFolder {
public:
    KeepWorkingFolder() : saved_(std::filesystem::current_path(error_)) {}
    ~KeepWorkingFolder() {
        if (!error_) {
            std::filesystem::current_path(saved_, error_);
        }
    }
    KeepWorkingFolder(const KeepWorkingFolder&) = delete;
    KeepWorkingFolder& operator=(const KeepWorkingFolder&) = delete;

private:
    std::error_code error_;
    std::filesystem::path saved_;
};

} // namespace

const char* InstallSourceLabel(InstallSource source) {
    return Tr(source == InstallSource::kPackage ? "From PKG file..." : "From extracted folder...");
}

const char* InstallSourceTitle(InstallSource source, PackageKind kind) {
    if (kind == PackageKind::kMod) {
        return Tr(source == InstallSource::kFolder ? "Select the mod's folder" : "Select the translation's package (.pkg)");
    }
    if (kind == PackageKind::kUpdate || kind == PackageKind::kUpdateOfBase) {
        return Tr(source == InstallSource::kFolder ? "Select your 13 Sentinels: Aegis Rim extracted update folder"
                                                   : "Select your 13 Sentinels: Aegis Rim update package");
    }
    return Tr(source == InstallSource::kFolder ? "Select your 13 Sentinels: Aegis Rim extracted game folder"
                                               : "Select your 13 Sentinels: Aegis Rim base game package");
}

std::string ChooseInstallSource(InstallSource source, PackageKind kind, const SourceChoosers& choosers) {
    const KeepWorkingFolder keep;
    const char* title = InstallSourceTitle(source, kind);
    if (source == InstallSource::kFolder) {
        return choosers.folder ? choosers.folder(title) : std::string();
    }
    return choosers.file ? choosers.file(title, {{Tr("PS4 packages (*.pkg)"), "*.pkg"}}) : std::string();
}

bool UseOwnChooser(std::string_view preference, const std::function<bool()>& desktop_has_chooser) {
    return preference.empty() ? !desktop_has_chooser() : preference == "builtin";
}

bool DesktopHasChooser() {
#ifdef _WIN32
    return true;
#else
    return std::system("command -v zenity >/dev/null 2>&1 || command -v kdialog >/dev/null 2>&1") == 0;
#endif
}

const char* InstallBlockedReason(const InstallActivity& activity) {
    if (activity.build_pinned) {
        return Tr("This run is pinned to one game version, so nothing can be installed.");
    }
    if (activity.installing) {
        return Tr("Wait for the current install to finish.");
    }
    if (activity.changing_files) {
        return Tr("Wait for the game file changes to finish.");
    }
    if (activity.choosing) {
        return Tr("Finish choosing the game files first.");
    }
    return nullptr;
}

bool StartInstallTask(trg::Task& task, const InstallRequest& request, const std::filesystem::path& path, const GameRoots& roots,
                      InstallHooks hooks, std::shared_ptr<InstallResult> outcome, std::span<const GameBuild> builds) {
    const char* label = request.source == InstallSource::kFolder ? "Checking game folder..." : "Checking the package...";
    hooks.expected = request.kind;
    return task.Start(label, [source = request.source, path, roots, hooks = std::move(hooks), outcome = std::move(outcome),
                              builds](trg::Task& running) mutable {
        hooks.phase = [&running](const char* text) {
            running.SetLabel(text);
            running.Progress(0, 0);
        };
        hooks.progress = [&running](uint64_t done, uint64_t total) {
            running.Progress(static_cast<long long>(done), static_cast<long long>(total));
            return !running.cancelled();
        };
        *outcome = InstallGame(source, path, roots, hooks, builds);
        return outcome->ok() ? std::string() : DescribeInstall(*outcome).title;
    });
}

} // namespace tsr
