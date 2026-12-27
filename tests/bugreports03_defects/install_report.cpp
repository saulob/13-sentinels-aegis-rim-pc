#define ReportOfAttempt SoundReportOfAttempt
#include "../../launcher/install_report.cpp"
#undef ReportOfAttempt

#include "defects.h"

namespace tsr {

std::shared_ptr<const AttemptReport> ReportOfAttempt(const InstallResult& result, std::string log_name) {
    static std::shared_ptr<const AttemptReport> earlier;
    std::shared_ptr<const AttemptReport> report = SoundReportOfAttempt(result, std::move(log_name));
    if (report && defects::Has(defects::Defect::kTellPath)) {
        auto told = std::make_shared<AttemptReport>(*report);
        told->text += result.detail;
        report = told;
    }
    const std::shared_ptr<const AttemptReport> before = std::exchange(earlier, report);
    return defects::Has(defects::Defect::kKeepEarlierReport) && before ? before : report;
}

} // namespace tsr
