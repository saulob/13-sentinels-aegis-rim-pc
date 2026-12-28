#define OutlineLog SoundOutlineLog
#define LogForReport SoundLogForReport
#include "../../launcher/report_log.cpp"
#undef OutlineLog
#undef LogForReport

#include "defects.h"

namespace tsr {

using defects::Defect;

LogOutline OutlineLog(const std::filesystem::path& file) {
    LogOutline outline = SoundOutlineLog(file);
    const uint64_t window = defects::Has(Defect::kWindowOf256KiB) ? 256 * 1024 : defects::Has(Defect::kOnlyLast4MiB) ? 4 * 1024 * 1024 : outline.bytes;
    std::erase_if(outline.diagnoses, [&](const LogRange& diagnosis) { return diagnosis.begin + window < outline.bytes; });
    return outline;
}

static void EraseLines(std::string& text, std::string_view start) {
    for (size_t at = text.find(start); at != std::string::npos; at = text.find(start, at)) text.erase(at + 1, text.find('\n', at + 1) - at);
}

std::optional<ReportLog> LogForReport(const std::filesystem::path& file, const LogOutline& outline, const PrivateFacts& facts) {
    std::optional<ReportLog> log = SoundLogForReport(file, outline, facts);
    if (!log) return log;
    std::string& text = log->text;
    if (defects::Has(Defect::kLogOf64KiB)) text = LastBytes(text, 64 * 1024);
    if (defects::Has(Defect::kCutCharacter)) text.resize(text.size() - 2);
    if (defects::Has(Defect::kLosePlaces)) EraseLines(text, "\n  point ");
    if (const size_t at = text.find("SHA-256 "); defects::Has(Defect::kCutHash) && at != std::string::npos) {
        const std::string hash = text.substr(at + 8, 64);
        for (size_t each = at; each != std::string::npos; each = text.find(hash, each)) text.erase(each == at ? at + 40 : each + 32, 8);
    }
    if (const size_t relation = text.find("; hangs on "); defects::Has(Defect::kCutRelation) && relation != std::string::npos) {
        text.erase(relation, text.find('\n', relation) - relation);
    }
    return log;
}

} // namespace tsr
