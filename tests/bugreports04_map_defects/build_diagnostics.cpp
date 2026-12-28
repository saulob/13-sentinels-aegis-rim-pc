#define DiagnoseUnsupportedBuild SoundDiagnoseUnsupportedBuild
#include "../../launcher/build_diagnostics.cpp"
#undef DiagnoseUnsupportedBuild

#include "defects.h"

#include <fstream>

namespace tsr {

using defects::Defect;

UnsupportedReport DiagnoseUnsupportedBuild(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    if (defects::Has(Defect::kStopAtVersion) && !CheckSfoIdentity(sfo, builds).build) {
        UnsupportedReport stopped;
        stopped.recognized = true;
        stopped.lines = {kDiagnosticsBegin, "  VERSION: " + SfoString(sfo, "VERSION") + " is not supported", kDiagnosticsEnd};
        return stopped;
    }
    UnsupportedReport report = SoundDiagnoseUnsupportedBuild(source, sfo, builds);
    if (defects::Has(Defect::kOldReport)) {
        std::erase_if(report.lines, [inside = false](const std::string& line) mutable {
            inside = line.starts_with(kBuildMapBegin) || (inside && line.starts_with("  "));
            return inside;
        });
    }
    if (defects::Has(Defect::kTellSystem) && !report.lines.empty()) {
#ifdef _WIN32
        report.lines.insert(report.lines.begin() + 1, "  read on Windows");
#else
        report.lines.insert(report.lines.begin() + 1, "  read on Linux");
#endif
    }
    if (defects::Has(Defect::kChangeInstallation)) {
        std::ofstream(defects::installation / "diagnosed.txt") << "a trace";
    }
    return report;
}

} // namespace tsr
