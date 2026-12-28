#include "defects.h"
#include "report_log.h"

#define FitsReport(bytes) FitsReport((bytes) + defects::ReserveFor(bytes))
#define OutlineLog SoundOutlineLog
#define LogForReport SoundLogForReport
#include "../../launcher/report_log.cpp"
#undef OutlineLog
#undef LogForReport
#undef FitsReport

namespace tsr {

using defects::Defect;

LogOutline OutlineLog(const std::filesystem::path& file) {
    LogOutline outline = SoundOutlineLog(file);
    if (defects::Has(Defect::kFirst256KiB)) {
        std::erase_if(outline.diagnoses, [](const LogRange& diagnosis) { return diagnosis.end > 256 * 1024; });
    }
    return outline;
}

// The last line with `part`.
static void EraseLast(std::string& text, std::string_view part) {
    if (const size_t at = text.rfind(part); at != std::string::npos) {
        const size_t line = text.rfind('\n', at) + 1;
        text.erase(line, text.find('\n', at) + 1 - line);
    }
}

std::optional<ReportLog> LogForReport(const std::filesystem::path& file, const LogOutline& outline, const PrivateFacts& facts) {
    std::optional<ReportLog> log = SoundLogForReport(file, outline, facts);
    if (!log) {
        return log;
    }
    std::string& text = log->text;
    if (defects::Has(Defect::kSilentCut)) {
        while (text.find("INCOMPLETE") != std::string::npos) {
            EraseLast(text, "INCOMPLETE");
        }
    }
    for (const auto& [defect, part] : {std::pair(Defect::kLoseLastPlaces, "  point "), std::pair(Defect::kLoseHash, "SHA-256 "),
                                       std::pair(Defect::kLoseRelation, "; hangs on "), std::pair(Defect::kLoseValidator, "validator on the sites found")}) {
        if (defects::Has(defect)) {
            EraseLast(text, part);
        }
    }
    if (defects::Has(Defect::kMixAttempts) && outline.diagnoses.size() > 1) {
        const LogRange& old = outline.diagnoses.front();
        text = ReadLogPart(file, old.begin, 4000) + text;
    }
    if (defects::Has(Defect::kCutLetter)) {
        text.resize(text.size() - 2);
    }
    if (defects::Has(Defect::kReportOf60KiB)) {
        text = LastBytes(text, 60 * 1024);
    }
    return log;
}

} // namespace tsr
