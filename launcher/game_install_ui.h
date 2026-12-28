// The Play page's installation buttons, each with the choice between a PKG file and an extracted folder, and the notice of
// a failed installation.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "incident_report.h"
#include "install_source.h"
#include "read_only_text.h"
#include "trg/launcher.h"

namespace tsr {

// "Install game...", or "Reinstall game..." once one is installed. The result is what the player chose; `allowed` is asked
// before the choice is offered and tells the player when it cannot be.
std::optional<InstallRequest> InstallGameButton(trg::Ui& ui, bool reinstall, const std::function<bool()>& allowed);
std::optional<InstallRequest> InstallUpdateButton(bool disabled, const std::function<bool()>& allowed);
// For a refused base game that `update` completes: asks for that update.
std::optional<InstallRequest> InstallWithUpdateButton(const GameBuild& update, const std::function<bool()>& allowed);
std::optional<InstallRequest> InstallModButton(trg::Ui& ui, const std::function<bool()>& allowed);

// Why the last installation failed. When it left a technical report, the player can read it, save it or open the Bug
// Report page with it; nothing here sends anything.
class InstallFailureNotice {
public:
    // `report` is null when there is none. A saved copy goes into `reports_dir`.
    void Show(InstallMessage message, std::shared_ptr<const IncidentPackage> report, std::filesystem::path reports_dir);
    // The report of the notice that is shown, when it took longer than the notice.
    void Offer(std::shared_ptr<const IncidentPackage> report) { report_ = std::move(report); }
    void Clear() { *this = InstallFailureNotice(); }
    // True when the player asked for the Bug Report page.
    bool Draw(trg::Ui& ui);

private:
    InstallMessage message_;
    std::shared_ptr<const IncidentPackage> report_;
    std::filesystem::path reports_dir_;
    ReadOnlyText opened_; // the report while it is viewed
    std::filesystem::path saved_;
    bool save_failed_ = false;
};

} // namespace tsr
