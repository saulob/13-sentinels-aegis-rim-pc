#include "install_report.h"

#include <utility>

namespace tsr {

std::shared_ptr<const AttemptReport> ReportOfAttempt(const InstallResult& result, std::string log_name) {
    if (result.ok() || result.diagnostics.empty()) {
        return nullptr;
    }
    auto report = std::make_shared<AttemptReport>();
    const DiagnosedGame& game = result.diagnosed;
    report->reason = DescribeInstall(result).title;
    report->game = game.name.empty() ? "Not identified" : game.name;
    report->app_ver = game.app_ver;
    report->title_id = game.title_id;
    report->eboot_sha256 = game.eboot_sha256;
    report->log_name = std::move(log_name);
    report->text = "Installation refused: " + report->reason + "\n";
    if (!result.access.failed() && result.stage.empty()) { // those details have paths of this PC
        report->text += "  " + result.detail + "\n";
    }
    if (!result.mixed.empty()) {
        report->text += "  " + result.mixed + "\n";
    }
    for (const std::string& line : result.diagnostics) {
        report->text += line + "\n";
    }
    return report;
}

std::vector<std::string> AttemptLogLines(const InstallResult& result, size_t attempt) {
    if (result.ok() || result.diagnostics.empty()) {
        return {};
    }
    std::vector<std::string> lines{kAttemptLine + std::to_string(attempt) + " of this session was refused: " + DescribeInstall(result).title};
    lines.insert(lines.end(), result.diagnostics.begin(), result.diagnostics.end());
    return lines;
}

} // namespace tsr
